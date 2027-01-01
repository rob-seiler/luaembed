#include <detail/TableIteration.hpp>
#include <lua/lua.hpp>

#include <stdexcept>

namespace Lua {
namespace detail {

namespace {

void reserve(lua_State* L, int slots) {
	if (!lua_checkstack(L, slots)) throw std::runtime_error("luaembed: LuaRef: Lua stack overflow");
}

// [table, key] -> [key, value] of the next field, or nothing after the last.
int nextProtected(lua_State* L) {
	return lua_next(L, 1) != 0 ? 2 : 0;
}

} // namespace

lua_State* TableCursor::nextField() {
	lua_State* L = LuaRefAccess::stateOf(m_table); // throws if the VM is gone
	reserve(L, 6);
	StackGuard guard(L, 0);
	m_table.push(L);
	const int table = lua_gettop(L);
	m_key.push(L); // nil before the first field
	bool found = lua_isnil(L, -1);
	if (!found) {
		lua_pushvalue(L, -1);
		found = lua_rawget(L, table) != LUA_TNIL;
		lua_pop(L, 1);
	}
	if (found) {
		if (lua_next(L, table) == 0) return nullptr;
	} else {
		// The loop body cleared the current field. Lua goes on from it, unless
		// the table was rebuilt meanwhile (a new field): lua_next then raises
		// an error, which nothing would catch on the host side.
		lua_pushcfunction(L, nextProtected);
		lua_insert(L, -2);
		lua_pushvalue(L, table);
		lua_insert(L, -2);
		if (lua_pcall(L, 2, 2, 0) != LUA_OK) {
			throw std::logic_error("luaembed: LuaRef::fields: a field was added to the table during the loop");
		}
		if (lua_isnil(L, -2)) return nullptr;
	}
	// [table, key, value]: remember the key. Its registry slot is made once.
	lua_pushvalue(L, -2);
	if (m_key.isNil()) {
		m_key = LuaRef::fromStack(L, -1);
		lua_pop(L, 1);
	} else {
		lua_rawseti(L, LUA_REGISTRYINDEX, LuaRefAccess::registryIndex(m_key));
	}
	lua_remove(L, table);
	guard.release();
	return L;
}

lua_State* TableCursor::nextElement() {
	lua_State* L = LuaRefAccess::stateOf(m_table);
	reserve(L, 3);
	m_table.push(L);
	if (lua_rawgeti(L, -1, ++m_index) == LUA_TNIL) {
		lua_pop(L, 2);
		return nullptr;
	}
	lua_remove(L, -2);
	return L;
}

std::string TableCursor::fieldName(lua_State* L, int keyIndex) {
	// lua_tostring only on a string: it would turn a number key into one.
	if (lua_type(L, keyIndex) == LUA_TSTRING) return std::string("field '") + lua_tostring(L, keyIndex) + "'";
	if (lua_isinteger(L, keyIndex)) return "field " + std::to_string(lua_tointeger(L, keyIndex));
	return std::string("field with a ") + luaL_typename(L, keyIndex) + " key";
}

std::string TableCursor::elementName() const {
	return "element " + std::to_string(m_index);
}

} // namespace detail
} // namespace Lua
