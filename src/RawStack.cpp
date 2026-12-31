#include <RawStack.hpp>
#include <StackGuard.hpp>
#include <State.hpp>
#include <lua/lua.hpp>

#include "InlineStorage.hpp"

namespace Lua {

RawStack::RawStack(const State& state) noexcept : RawStack(state.getState()) {}

bool RawStack::assignMetaTable(const char* name) {
	const bool found = (luaL_getmetatable(m_state, name) == LUA_TTABLE);
	DefaultStackGuard guard(m_state); // governs the value luaL_getmetatable pushed
	if (!found) return false;
	lua_setmetatable(m_state, -2); // consumes the metatable
	guard.release();
	return true;
}

#if LUAEMBED_HAS_EXTERNAL_STRINGS
void RawStack::pushExternalString(const std::string& s) {
	if (detail::hasInlineStorage(s)) {
		// SBO: bytes live inside the std::string object. Referencing them
		// externally would tie Lua to the object's address — not safe. Have
		// Lua make its own copy; the cost is tiny (a handful of bytes).
		Basics::pushString(m_state, s.data(), s.size());
	} else {
		// Heap buffer: address is stable regardless of where the std::string
		// header lives. Safe to reference without copying.
		Basics::pushExternalString(m_state, s.data(), s.size(), nullptr, nullptr);
	}
}
#endif

} // namespace Lua
