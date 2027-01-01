#include <State.hpp>
#include <lua/lua.hpp>

#include "InlineStorage.hpp"
#include "Limits.hpp"
#include "LuaCompat.hpp"
#include <detail/CallGuard.hpp>

#include <cstddef>
#include <cstring>   //std::strlen
#include <stdexcept> //std::logic_error
#include <string>
#include <utility>   //std::exchange

namespace Lua {

State::State(Library libraries, const Policy& policy)
: m_state(detail::StateRegistry::newVM()),
  m_context(detail::StateRegistry::acquire(m_state, m_isMain)),
  m_registry(m_state)
{
	initOwned(libraries, policy);
}

State::State(Library libraries, Allocator allocator, void* allocatorData, const Policy& policy)
: m_state(detail::StateRegistry::newVM(allocator, allocatorData)),
  m_context(detail::StateRegistry::acquire(m_state, m_isMain)),
  m_registry(m_state)
{
	initOwned(libraries, policy);
}

void State::initOwned(Library libraries, const Policy& policy) {
	m_context->binaryChunks = policy.binaryChunks;
	m_context->restrictedBaseLibrary = policy.restrictedBaseLibrary;
	m_context->refuseFinalizers = policy.refuseFinalizers;
	// Manual release on body-throw: ~State doesn't run when a ctor body
	// throws and m_context has no RAII handle.
	try {
		m_context->excludedFunctions = policy.excludedFunctions;
		detail::librariesWithExclusions(m_context); // reject unknown names up front
		detail::trackMemory(m_context); // memoryUsed / setMemoryLimit
		openLibrary(libraries);
	} catch (...) {
		detail::StateRegistry::release(m_context);
		throw;
	}
}

State::State(lua_State* state)
: m_state(state),
  m_context(detail::StateRegistry::acquire(m_state, m_isMain)),
  m_registry(m_state)
{
	// No body try/catch: m_registry wraps LUA_REGISTRYINDEX, always a table,
	// so its ctor can't throw on a sane lua_State.
}

State::~State() {
	// Tear down any debug hook with the main wrapper that registered it —
	// the lambda may capture references whose lifetime is tied to its scope.
	if (m_isMain) {
		m_context->debugHook = {};
		m_context->debugMask = 0;
		detail::applyHook(m_context); // keeps an instruction budget's hook
	}
	detail::StateRegistry::release(m_context);
}

#if LUAEMBED_HAS_EXTERNAL_STRINGS
void State::transferStringOwnership(std::string s) {
	// Pre-condition: caller previously pushed this string via RawStack::pushExternalString.
	// Whether that push went the SBO-copy path or the external-reference path is
	// re-derived here from the same SBO check, so the two stay in sync.
	if (detail::hasInlineStorage(s)) {
		// Lua already owns its own copy from the push. Nothing to anchor.
		return;
	}
	// Long string: swap the heap buffer into a heap-allocated std::string holder.
	// std::string swap on two long strings is a pointer swap — the buffer Lua
	// references does not move. Then hand the holder to anchorOwned, which
	// takes responsibility for either anchoring it in the registry or freeing
	// it if Lua throws partway through.
	auto* holder = new std::string;
	holder->swap(s);
	anchorOwned(holder, &State::deleteTyped<std::string>);
}
#endif

void State::anchorOwned(void* ptr, void (*deleter)(void*)) {
	// Local scope guard: owns ptr until ownership is committed to Lua's GC.
	// If any Lua call below throws before the commit point, the guard's
	// destructor runs and frees ptr. After the commit point (lua_setmetatable
	// installs __gc), we release the guard so Lua's GC is the sole owner.
	struct Guard {
		void* ptr;
		void (*deleter)(void*);
		~Guard() { if (ptr) deleter(ptr); }
	} guard{ptr, deleter};

	void** slot = static_cast<void**>(lua_newuserdatauv(m_state, sizeof(void*), 0));
	*slot = ptr;

	lua_createtable(m_state, 0, 1);
	// The __gc closure carries the deleter as its single upvalue (lightuserdata
	// holding a void(*)(void*)). Push order and the upvalueindex(1) read below
	// must stay in sync — if you add upvalues here, fix the index in the lambda.
	lua_pushlightuserdata(m_state, reinterpret_cast<void*>(deleter));
	lua_pushcclosure(m_state, [](lua_State* L) -> int {
		// Only as a finalizer (a script can reach this closure through
		// debug.getregistry and call it, or install it as another value's
		// __gc): then the argument is the anchor whose metatable holds it, as
		// long as it is a userdata of the anchor's size. Idempotent besides.
		if (!detail::calledAsFinalizer(L) || lua_type(L, 1) != LUA_TUSERDATA ||
		    lua_rawlen(L, 1) != sizeof(void*)) {
			return 0;
		}
		void** s = static_cast<void**>(lua_touserdata(L, 1));
		if (*s == nullptr) return 0;
		auto del = reinterpret_cast<void(*)(void*)>(
			lua_touserdata(L, lua_upvalueindex(1)));
		del(std::exchange(*s, nullptr));
		return 0;
	}, 1);
	lua_setfield(m_state, -2, "__gc");
	lua_setmetatable(m_state, -2);
	// Commit: Lua's GC now owns ptr via __gc. Even if luaL_ref throws below,
	// the userdata is unreferenced after stack unwinding and Lua will collect
	// it, running our deleter exactly once. Releasing the guard here ensures
	// we don't double-free.
	guard.ptr = nullptr;

	luaL_ref(m_state, LUA_REGISTRYINDEX);
}

void State::openLibrary(Library library) {
	detail::openSelectedLibs(m_state, static_cast<int>(library), 0);
	if (library & LibBase) detail::applyBasePolicy(m_state, m_context);
	if (!m_context->excludedFunctions.empty()) detail::applyExclusions(m_state, m_context, library);
}

void State::preloadLibrary(Library library) {
	// A preloaded base library would be opened by require("_G") without the
	// policy (dofile, loadfile, binary load, setmetatable with __gc back), so
	// a restrictive policy leaves it out.
	if (m_context->restrictedBaseLibrary || !m_context->binaryChunks || m_context->refuseFinalizers)
		library &= ~LibBase;
	// Likewise a library with excluded functions: require would open it whole.
	library &= ~detail::librariesWithExclusions(m_context);
	detail::openSelectedLibs(m_state, 0, static_cast<int>(library));
}

void State::addModuleSearchPath(const std::string& pattern, bool forNativeModule) {
	if (Basics::pushGlobal(m_state, "package") != Type::Table) {
		lua_pop(m_state, 1);
		return; // LibPackage not loaded — no package table to extend
	}
	DefaultStackGuard packageGuard(m_state); // pops the package table on every exit path

	const char* fieldName = forNativeModule ? "cpath" : "path";

	std::string combined;
	{
		lua_pushstring(m_state, fieldName);
		lua_rawget(m_state, -2);              // push current path/cpath (raw: no script metamethods)
		DefaultStackGuard pathGuard(m_state); // pops it even if the string ops below throw bad_alloc
		size_t currentLen = 0;
		const char* current = lua_tolstring(m_state, -1, &currentLen);

		combined.reserve(pattern.size() + 1 + currentLen);
		combined.append(pattern);
		if (current && currentLen > 0) {
			combined.push_back(';');
			combined.append(current, currentLen);
		}
	} // pathGuard pops the old path here; `current` is no longer referenced

	lua_pushstring(m_state, fieldName);
	lua_pushlstring(m_state, combined.data(), combined.size());
	lua_rawset(m_state, -3);
}

void State::registerNativeFunction(const char* name, NativeFunction func, int numUpValues) {
	lua_pushcclosure(m_state, func, numUpValues);
	Basics::setGlobal(m_state, name);
}

void State::overrideLuaFunction(const char* name, NativeFunction func) {
	// The globals table itself, not the global "_G" (a script may replace
	// it), written raw like every global (Basics::setGlobal).
	lua_pushcclosure(m_state, func, 0);
	Basics::setGlobal(m_state, name);
}

LuaError::Status State::loadAndExecuteScript(const char* code) {
	// Split load/exec explicitly (instead of luaL_dostring) so that load
	// failures and runtime failures land in distinct LuaError categories.
	const auto loadRc = m_caller.reportStatus(LuaError::Category::Load, Registry::loadString(m_state, code));
	if (loadRc != LuaError::Status::Ok) return loadRc;
	return m_caller.finishCall(m_caller.callFunction(0, LUA_MULTRET));
}

LuaError::Status State::loadAndExecuteScript(const File& path) {
	// Share Registry::loadFile so path-encoding handling (notably non-ASCII
	// paths on Windows) lives in exactly one place. We do NOT use luaL_dofile
	// because that macro expands to (load || pcall), collapsing every non-zero
	// status to 1 — preserving LUA_ERRFILE / LUA_ERRSYNTAX / LUA_ERRRUN is the
	// entire point of the file-loading overload.
	const auto loadRc = m_caller.reportStatus(LuaError::Category::Load, Registry::loadFile(m_state, path));
	if (loadRc != LuaError::Status::Ok) return loadRc;
	return m_caller.finishCall(m_caller.callFunction(0, LUA_MULTRET));
}

std::optional<LuaRef> State::load(const char* code, const char* chunkName, const char* mode) {
	const auto rc = Registry::loadString(m_state, code, chunkName, mode);
	if (m_caller.reportStatus(LuaError::Category::Load, rc) != LuaError::Status::Ok) return std::nullopt;
	StackGuard guard(m_state); // pops the chunk, also when fromStack throws
	return LuaRef::fromStack(m_state, -1);
}

std::optional<LuaRef> State::load(const std::string& code, const char* chunkName, const char* mode) {
	// By length, not strlen: a binary chunk (string.dump) holds NUL bytes.
	const auto rc = static_cast<LuaError::Status>(luaL_loadbufferx(
		m_state, code.data(), code.size(), chunkName != nullptr ? chunkName : code.c_str(),
		detail::chunkMode(m_state, mode)));
	if (m_caller.reportStatus(LuaError::Category::Load, rc) != LuaError::Status::Ok) return std::nullopt;
	StackGuard guard(m_state); // pops the chunk, also when fromStack throws
	return LuaRef::fromStack(m_state, -1);
}

std::optional<LuaRef> State::load(const File& path) {
	if (m_caller.reportStatus(LuaError::Category::Load, Registry::loadFile(m_state, path)) != LuaError::Status::Ok) {
		return std::nullopt;
	}
	StackGuard guard(m_state);
	return LuaRef::fromStack(m_state, -1);
}

void State::collectGarbage() {
	lua_gc(m_state, LUA_GCCOLLECT);
}

bool State::collectGarbageStep(int kilobytes) {
	return lua_gc(m_state, LUA_GCSTEP, kilobytes) != 0;
}

LuaRef State::newTable(int arraySize, int fieldCount) {
	if (!lua_checkstack(m_state, 1)) throw std::runtime_error("luaembed: newTable: Lua stack overflow");
	lua_createtable(m_state, arraySize, fieldCount);
	StackGuard guard(m_state); // pops the table, also when fromStack throws
	return LuaRef::fromStack(m_state, -1);
}

void State::createTable(const char* name, TableFunction workOnTable) {
	if (name == nullptr) throw std::invalid_argument("luaembed: createTable: the name is null");
	lua_newtable(m_state);
	DefaultStackGuard guard(m_state);  // pops the partial table if workOnTable throws
	Table table(m_state, -1);   // the table is on top of the stack
	workOnTable(table);
	guard.release();            // succeeded — commit
	Basics::setGlobal(m_state, name); // consumes the table
}

void State::createMetaTable(const char* name, TableFunction workOnTable) {
	luaL_newmetatable(m_state, name);
	DefaultStackGuard guard(m_state);  // always pops the metatable; also on throw
	Table table(m_state, -1); // the table is on top of the stack
	workOnTable(table);
}

} // namespace Lua