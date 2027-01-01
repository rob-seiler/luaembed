#include <Function.hpp>
#include <detail/UserDataRef.hpp>
#include <lua/lua.hpp>

#include <cstdlib>
#include <string>

namespace Lua {
namespace detail {

CallbackCall::CallbackCall(const LuaRef& fn, int numArgs, int numResults)
	: m_main(fn.mainThread()), // throws if the VM is gone
	  m_context(StateRegistry::retain(StateRegistry::find(m_main))),
	  m_caller(m_context.get(), m_main),
	  m_top(lua_gettop(m_main)),
	  m_numArgs(numArgs),
	  m_numResults(numResults) {
	reserve();
	fn.push(m_main);
}

CallbackCall::CallbackCall(const LuaRef& ref, Basics::NativeFunction fn, int numArgs, int numResults)
	: m_main(ref.mainThread()),
	  m_context(StateRegistry::retain(StateRegistry::find(m_main))),
	  m_caller(m_context.get(), m_main),
	  m_top(lua_gettop(m_main)),
	  m_numArgs(numArgs),
	  m_numResults(numResults) {
	reserve();
	lua_pushcfunction(m_main, fn);
}

void CallbackCall::reserve() {
	if (!m_caller.hasCallStackRoom(static_cast<std::size_t>(m_numArgs), m_numResults)) {
		throw LuaException(LuaError{LuaError::Category::Runtime, LuaError::Status::StackOverflow,
		                            "callback: stack overflow (" + std::to_string(m_numArgs) +
		                                " arguments, " + std::to_string(m_numResults) + " results)"});
	}
}

CallbackCall::~CallbackCall() {
	lua_settop(m_main, m_top);
}

lua_State* CallbackCall::state() const noexcept {
	return m_main;
}

void CallbackCall::call() {
	const int status = m_caller.callFunction(m_numArgs, m_numResults);
	if (status != LUA_OK) {
		// One error object on top, also for a stopped call.
		throw LuaException(m_caller.popErrorFromStack(LuaError::Category::Runtime,
		                                             static_cast<LuaError::Status>(status)));
	}
}

void CallbackCall::throwResultMismatch(int position, int count, Basics::NativeFunction describer) {
	const std::string reason = m_caller.readFailureReason(position - count - 1, describer);
	throw LuaException(LuaError{LuaError::Category::Runtime, LuaError::Status::ResultTypeMismatch,
	                            "callback: result " + std::to_string(position) + ": " + reason});
}

void raiseNotAFunction(lua_State* L, int index) {
	if (index > 0) raiseArgumentType(L, index, "function");
	luaL_error(L, "function expected, got %s", luaL_typename(L, index));
	std::abort(); // not reached: both raise
}

} // namespace detail

std::string LuaRef::toString() const {
	if (m_main == nullptr) return "nil";
	// Protected also without __tostring: making the string may hit the memory limit.
	detail::CallbackCall call(*this, [](lua_State* L) -> int {
		luaL_tolstring(L, 1, nullptr);
		return 1;
	}, 1, 1);
	push(call.state());
	call.call();
	std::size_t length = 0;
	const char* text = lua_tolstring(call.state(), -1, &length);
	return std::string(text, length);
}

} // namespace Lua
