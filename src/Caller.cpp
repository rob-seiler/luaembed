#include <detail/Caller.hpp>
#include <lua/lua.hpp>
#include <luaembed_fastpath.h>

#include "Limits.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <string>
#include <utility>

namespace Lua {
namespace detail {

namespace {
// Lua's stack limit (ldo.c; luaconf.h may override it).
#if defined(LUAI_MAXSTACK)
constexpr std::size_t kMaxStackSlots = LUAI_MAXSTACK;
#else
constexpr std::size_t kMaxStackSlots = 1000000;
#endif

// Statuses for which Lua left an error object on the top of the stack.
// Everything else (Ok, Yield, and the synthetic luaembed-side codes with
// negative values) carries its message inline and must NOT trigger a
// stack pop — luaL_tolstring on whatever happens to be at -1 would
// stringify a bogus value (or push nil on an empty stack).
bool hasStackError(LuaError::Status s) {
	using S = LuaError::Status;
	switch (s) {
		case S::RuntimeError:
		case S::SyntaxError:
		case S::MemoryError:
		case S::MsgHandlerError:
		case S::FileError:
		case S::Interrupted:     // luaembed-detected, but Lua raised the error
		case S::BudgetExceeded:
			return true;
		default:
			return false;
	}
}

// pcall message handler. Captures the traceback out-of-band into the
// per-VM context (upvalue 1) and returns the error object UNTOUCHED —
// unlike lua.c's msghandler, which concatenates message and traceback
// into one string. Keeping them apart means the error object stringifies
// identically with and without the opt-in (length-aware, __tostring-
// honoring, via popErrorFromStack) and no message can fake a traceback.
int tracebackHandler(lua_State* L) {
	auto* ctx = static_cast<StateContext*>(
	    lua_touserdata(L, lua_upvalueindex(1)));
	luaL_traceback(L, L, nullptr, 1); // level 1: the function that raised
	size_t len = 0;
	const char* tb = lua_tolstring(L, -1, &len);
	// A C++ exception must not cross Lua (it would become status -1 and
	// leak the error object): without memory for the copy, drop the trace.
	// Plain C++ in the try, so no Lua error can be caught here.
	try {
		if (tb != nullptr) ctx->pendingTraceback.assign(tb, len);
	} catch (...) {
		ctx->pendingTraceback.clear();
	}
	lua_pop(L, 1);
	return 1; // the original error object (stack slot 1)
}
} // namespace

LuaError Caller::popErrorFromStack(LuaError::Category category, LuaError::Status status) {
	LuaError err{category, status, {}};

	// Lua guarantees exactly one error object on the stack top after a failed
	// luaL_loadstring / lua_pcall — we must consume it on every path, even
	// when it's not a string (e.g. `error({...})` propagates a table).
	// StackGuard restores the top below it, whatever is pushed meanwhile.
	StackGuard guard(m_state);
	std::string text;
	if (lua_type(m_state, -1) == LUA_TSTRING) {
		size_t len = 0;
		const char* s = lua_tolstring(m_state, -1, &len);
		text.assign(s, len);
	} else {
		// luaL_tolstring honors __tostring, so custom error objects surface a
		// useful message; it runs script code that may raise, and the call
		// has already returned: stringify under a pcall of its own, with the
		// limits enforced (an endless __tostring would hang the host).
		lua_pushcfunction(m_state, [](lua_State* L) -> int {
			luaL_tolstring(L, 1, nullptr);
			return 1;
		});
		lua_pushvalue(m_state, -2);
		int rc = LUA_OK;
		{
			ProtectedCall call(m_context, m_state);
			rc = call.finish(lua_pcall(m_state, 1, 1, 0));
		}
		if (rc == LUA_OK && lua_type(m_state, -1) == LUA_TSTRING) {
			size_t len = 0;
			const char* s = lua_tolstring(m_state, -1, &len);
			text.assign(s, len);
		} else {
			// As lua.c's message handler does for an object it cannot print.
			text = std::string("(error object is a ") + luaL_typename(m_state, -2) + " value)";
		}
	}
	// Consume-and-clear unconditionally: the msgh only fills the slot for
	// the failed call this pop belongs to, and clearing keeps a Load error
	// (which never runs the msgh) from inheriting an older call's trace.
	err.message = LuaMessage(std::move(text),
	                         std::exchange(m_context->pendingTraceback, std::string{}));
	return err;
}

void Caller::reportError(LuaError err) {
	if (m_context->policy.logger)  m_context->policy.logger->log(err);
	if (m_context->policy.handler) (*m_context->policy.handler)(err);
}

LuaError::Status Caller::reportStatus(LuaError::Category category, int rawStatus) {
	return reportStatus(category, static_cast<LuaError::Status>(rawStatus));
}

LuaError::Status Caller::reportStatus(LuaError::Category category, LuaError::Status status) {
	if (hasStackError(status)) {
		reportError(popErrorFromStack(category, status));
	} else {
		// Ok / Yield / synthetic (negative) statuses carry no stack object.
		// Callers with a synthetic failure must build the LuaError themselves
		// and route it through reportError() — not through this helper.
		assert((status == LuaError::Status::Ok ||
		        status == LuaError::Status::Yield) &&
		       "reportStatus: synthetic status routed through stack-popping path");
	}
	return status;
}

LuaError::Status Caller::reportLoadStatus(LuaError::Status status) {
	if (status == LuaError::Status::InvalidKey) {
		reportError(LuaError{LuaError::Category::Load, status,
		                     "loadScript: invalid registry key (nil, NaN or an unsupported type)"});
		return status;
	}
	return reportStatus(LuaError::Category::Load, status);
}

bool Caller::loadFunction(const CString& funcName) {
	// Raw lookup (no __index on _G) in one call: this runs on every host call.
	if (luaembed_rawgetglobal(m_state, funcName.get()) == LUA_TFUNCTION) {
		return true; // function left on the stack for the caller to invoke
	}
	lua_pop(m_state, 1); // not a function — don't leak the pushed value
	return false;
}

std::string Caller::readFailureReason(int slot, NativeFunction describer) {
	// Cold path: rerun the read as Stack<T>::get, protected, for the message
	// a bound function would get for the same value ("number expected, got nil").
	slot = lua_absindex(m_state, slot);
	std::string reason = std::string("unexpected ") + luaL_typename(m_state, slot);
	if (lua_checkstack(m_state, 2)) {
		lua_pushcfunction(m_state, describer);
		lua_pushvalue(m_state, slot);
		if (lua_pcall(m_state, 1, 0, 0) != LUA_OK) {
			if (const char* message = lua_tostring(m_state, -1)) reason = message;
			lua_pop(m_state, 1);
		}
	}
	return reason;
}

LuaError Caller::resultTypeMismatch(const char* api, const CString* name, int position,
                                   int depth, NativeFunction describer) {
	const std::string reason = readFailureReason(lua_absindex(m_state, -depth), describer);
	const std::string callee = name != nullptr ? "'" + std::string(name->view()) + "'" : "reference";
	return LuaError{LuaError::Category::Runtime, LuaError::Status::ResultTypeMismatch,
	                std::string(api) + ": " + callee + ": result " + std::to_string(position) +
	                    ": " + reason};
}

void Caller::reportResultMismatch(const char* api, const CString* name,
                                 NativeFunction describer) {
	LuaError error = resultTypeMismatch(api, name, 1, 1, describer);
	lua_pop(m_state, 1); // before the report: a throwing handler leaves the stack clean
	reportError(std::move(error));
}

bool Caller::hasCallStackRoom(std::size_t numArgs, int numResults) {
	// A host call only has the stack Lua left it (LUA_MINSTACK on a fresh VM)
	// and the API does not check pushes: reserve the function slot, every
	// argument and the fixed results up front, plus LUA_MINSTACK so pushing
	// one composite argument keeps the headroom it had before. lua_checkstack,
	// not luaL_checkstack: we are outside any protected frame.
	// A request past LUAI_MAXSTACK is refused up front: a failing
	// lua_checkstack leaves the stack at its error size until the next GC.
	const std::size_t results = numResults > 0 ? static_cast<std::size_t>(numResults) : 0;
	const std::size_t needed = std::max(numArgs, results) + 1 + LUA_MINSTACK;
	return numArgs <= kMaxStackSlots && needed <= kMaxStackSlots &&
	       lua_checkstack(m_state, static_cast<int>(needed));
}

LuaError::Status Caller::reportCallStackOverflow(const char* api, std::string_view callee,
                                                std::size_t numArgs, int numResults) {
	const std::size_t results = numResults > 0 ? static_cast<std::size_t>(numResults) : 0;
	reportError(LuaError{
	    LuaError::Category::Runtime, LuaError::Status::StackOverflow,
	    std::string(api) + ": " + std::string(callee) + ": Lua stack cannot hold " +
	    std::to_string(numArgs) + " arguments and " + std::to_string(results) + " results"});
	return LuaError::Status::StackOverflow;
}

LuaError::Status Caller::prepareCall(const char* api, const CString& name,
                                    std::size_t numArgs, int numResults) {
	if (!hasCallStackRoom(numArgs, numResults)) {
		return reportCallStackOverflow(api, "'" + std::string(name.view()) + "'", numArgs, numResults);
	}
	if (!loadFunction(name)) {
		// loadFunction already popped the non-function value on failure.
		reportError(LuaError{
		    LuaError::Category::Runtime, LuaError::Status::FunctionNotFound,
		    std::string(api) + ": '" + std::string(name.view()) + "' is not a function"});
		return LuaError::Status::FunctionNotFound;
	}
	return LuaError::Status::Ok;
}

LuaError::Status Caller::prepareCall(const char* api, const LuaRef& fn,
                                    std::size_t numArgs, int numResults) {
	if (!hasCallStackRoom(numArgs, numResults)) {
		return reportCallStackOverflow(api, "reference", numArgs, numResults);
	}
	fn.push(m_state); // throws (nothing pushed) for another VM or a dead one
	const int type = lua_type(m_state, -1);
	if (type != LUA_TFUNCTION) {
		lua_pop(m_state, 1);
		reportError(LuaError{
		    LuaError::Category::Runtime, LuaError::Status::FunctionNotFound,
		    std::string(api) + ": reference is not a function (" +
		    lua_typename(m_state, type) + ")"});
		return LuaError::Status::FunctionNotFound;
	}
	return LuaError::Status::Ok;
}

int Caller::callFunction(int numArgs, int numResults) {
	// The slot under the function. Read up front only when the traceback
	// handler needs it or the result count is open (LUA_MULTRET); with a
	// fixed count it is derived after the call, on the rare abort path.
	const bool fixedResults = numResults != LUA_MULTRET;
	const int below = (!fixedResults || m_context->tracebackEnabled)
	                      ? lua_gettop(m_state) - numArgs - 1
	                      : 0;
	int rc = LUA_OK;
	int status = LUA_OK;
	// Budget, interrupt and memory limit apply while this is open; it also
	// maps a call they stopped to Interrupted / BudgetExceeded.
	// lua_checkstack, not luaL_checkstack: the luaL variant raises, and we
	// are outside any protected frame here — degrade to a plain pcall
	// instead of risking a panic over the handler's extra slots.
	if (!m_context->tracebackEnabled || !lua_checkstack(m_state, 2)) {
		ProtectedCall call(m_context, m_state);
		rc = lua_pcall(m_state, numArgs, numResults, 0);
		status = call.finish(rc);
	} else {
		m_context->pendingTraceback.clear(); // never carry a stale trace forward
		const int base = below + 1; // the function's slot
		// The handler closure allocates before the pcall protects anything: create
		// it before ProtectedCall, whose memory limit may refuse growth (the host
		// may have pushed usage past it) and would then raise unprotected.
		lua_pushlightuserdata(m_state, m_context);
		lua_pushcclosure(m_state, tracebackHandler, 1);
		lua_insert(m_state, base);
		ProtectedCall call(m_context, m_state);
		rc = lua_pcall(m_state, numArgs, numResults, base);
		lua_remove(m_state, base); // results shift down; an error object stays on top
		status = call.finish(rc);
	}
	if ((rc < LUA_OK || rc > LUA_ERRERR) && status == rc) {
		// A C++ exception escaped a raw native function (registerNativeFunction):
		// Lua's catch(...) has no status for it (-1, or 255 in 5.5) and leaves
		// whatever was on top as the error object. Report it as a runtime error.
		lua_pop(m_state, 1);
		lua_pushliteral(m_state, "C++ exception escaped a native function");
		status = LUA_ERRRUN;
	}
	if (rc == LUA_OK && status != LUA_OK) {
		// Stopped, but a script pcall caught the abort and the call returned:
		// the caller expects one error object in place of the results. Outside
		// any protected call now, so the memory limit does not refuse this.
		lua_settop(m_state, fixedResults ? lua_gettop(m_state) - numResults : below);
		lua_pushstring(m_state, status == static_cast<int>(LuaError::Status::Interrupted)
		                            ? "script interrupted"
		                            : "instruction budget exceeded");
	}
	return status;
}

} // namespace detail
} // namespace Lua
