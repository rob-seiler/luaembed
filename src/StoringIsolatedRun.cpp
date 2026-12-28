#include <StoringIsolatedRun.hpp>

#include <lua/lua.hpp>

#include <string>

namespace Lua {

namespace {

// Counts what a copy would hold. The same string in many fields counts each
// time: the copy in C++ does not share it.
class PlainDataCheck {
public:
	PlainDataCheck(lua_State* L, const KeepLimits& limits) : L(L), m_limits(limits) {}

	std::string value(int index, int depth) {
		switch (lua_type(L, index)) {
			case LUA_TNIL:
			case LUA_TBOOLEAN:
			case LUA_TNUMBER: return {};
			case LUA_TSTRING: return string(index);
			case LUA_TTABLE: return table(lua_absindex(L, index), depth + 1);
			default: return std::string("cannot keep a ") + luaL_typename(L, index);
		}
	}

private:
	std::string string(int index) {
		std::size_t length = 0;
		lua_tolstring(L, index, &length);
		m_bytes += length;
		if (m_bytes <= m_limits.stringBytes) return {};
		return "more than " + std::to_string(m_limits.stringBytes) + " bytes of text";
	}

	std::string table(int index, int depth) {
		if (depth > m_limits.depth || !lua_checkstack(L, 4)) {
			return "tables nested deeper than " + std::to_string(m_limits.depth) + " levels (or cyclic)";
		}
		if (lua_getmetatable(L, index)) {
			lua_pop(L, 1);
			return "cannot keep a table with a metatable";
		}
		lua_pushnil(L);
		while (lua_next(L, index) != 0) {
			if (++m_entries > m_limits.entries) {
				lua_pop(L, 2);
				return "more than " + std::to_string(m_limits.entries) + " table entries";
			}
			// A table as a key would be copied, too: refused like an object.
			std::string problem = lua_type(L, -2) == LUA_TTABLE ? "cannot keep a table used as a key"
			                                                    : value(-2, depth);
			if (problem.empty()) problem = value(-1, depth);
			if (!problem.empty()) {
				lua_pop(L, 2);
				return problem;
			}
			lua_pop(L, 1); // the value; the key drives the next lua_next
		}
		return {};
	}

	lua_State* L;
	const KeepLimits& m_limits;
	int m_entries = 0;
	std::size_t m_bytes = 0;
};

} // namespace

std::string detail::plainDataProblem(lua_State* state, int index, const KeepLimits& limits) {
	return PlainDataCheck(state, limits).value(index, 0);
}

} // namespace Lua
