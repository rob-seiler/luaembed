#ifndef LUAEMBED_DETAIL_CALLABLE_HPP
#define LUAEMBED_DETAIL_CALLABLE_HPP

// Internal header: callable objects owned by Lua (binding.function with a
// lambda). The callable lives in a userdata, the first upvalue of its Lua
// function. Defined in src/Bind.cpp, the typed part is in <luaembed/Bind.hpp>.

struct lua_State;

namespace Lua {
namespace detail {

/// Start of the userdata that holds the callable.
struct CallableHeader {
	void (*destroy)(CallableHeader*) noexcept; ///< null once destroyed
};

/// Pushes the metatable whose __gc destroys a callable.
void pushCallableMetatable(lua_State* L);

/// The callable of the running function. Raises a Lua error if it is
/// destroyed: while the VM closes, a later finalizer can still call it.
CallableHeader* checkCallable(lua_State* L);

} // namespace detail
} // namespace Lua

#endif // LUAEMBED_DETAIL_CALLABLE_HPP
