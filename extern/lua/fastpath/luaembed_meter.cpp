#include "lua.h"

#include "lauxlib.h"

#include "luaembed_meter.h"

namespace {
// Registry key: only its address matters.
char kMeterKey = 0;
} // namespace

void luaembed_setmeter(lua_State* L, lua_CFunction meter) {
	lua_pushcfunction(L, meter);
	lua_rawsetp(L, LUA_REGISTRYINDEX, &kMeterKey);
}

void luaembed_reportsteps(lua_State* L, size_t steps) {
	// The callers are C functions with free slots left; the meter needs a few.
	luaL_checkstack(L, 5, "too many values to check the limits");
	lua_rawgetp(L, LUA_REGISTRYINDEX, &kMeterKey);
	const lua_CFunction meter = lua_tocfunction(L, -1);
	lua_pop(L, 1);
	if (meter == nullptr) return;
	lua_pushinteger(L, static_cast<lua_Integer>(steps));
	(void)meter(L);
	lua_pop(L, 1);
}
