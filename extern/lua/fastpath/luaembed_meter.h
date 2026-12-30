// Step counting for library functions that loop in C (find, gsub, table.move,
// table.sort, ...). They execute no VM instructions, so the count hook behind
// state.limits never runs in them. metering.cmake adds these calls to copies
// of lstrlib.c and ltablib.c; every LUAEMBED_METER_BLOCK steps are reported to
// luaembed (src/Limits.cpp), which raises when a limit is reached.
//
// Include after lua.h. Not installed.
#pragma once

#include <stddef.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

/// Sets the function that receives the steps of this VM's library functions:
/// called directly, with the number of steps on top of the stack. It may
/// raise. May raise a memory error itself; needs two free stack slots.
LUA_API void luaembed_setmeter(lua_State* L, lua_CFunction meter);

/// Hands @p steps to the function set by luaembed_setmeter, if any.
LUA_API void luaembed_reportsteps(lua_State* L, size_t steps);

#ifdef __cplusplus
}
#endif

#define LUAEMBED_METER_BLOCK 1000u

/// Adds @p n steps to the caller's counter. A step is about the work of one
/// VM instruction: a pattern item tried, a table element moved or compared.
static inline void luaembed_step(lua_State* L, size_t* steps, size_t n) {
	*steps += n;
	if (*steps >= LUAEMBED_METER_BLOCK) {
		const size_t block = *steps;
		*steps = 0;
		luaembed_reportsteps(L, block);
	}
}

/// memcmp(a, b, n) != 0, counting the bytes actually compared.
static inline int luaembed_differs(lua_State* L, size_t* steps, const char* a, const char* b, size_t n) {
	const size_t chunk = 4096;
	while (n > chunk) {
		if (memcmp(a, b, chunk) != 0) return 1;
		luaembed_step(L, steps, chunk / 64);
		a += chunk;
		b += chunk;
		n -= chunk;
	}
	return memcmp(a, b, n) != 0;
}
