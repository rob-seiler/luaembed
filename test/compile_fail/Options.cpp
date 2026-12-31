// Compile-fail check (CMakeLists.txt, luaembed_compile_fail_*): Lua::Options
// refers to an argument on the stack; reading one on the host side must stop
// the build. LUAEMBED_CASE picks one; CONTROL has to compile.

#include <luaembed/Bind.hpp>
#include <luaembed/Options.hpp>

#define CONTROL 0
#define GLOBAL 1
#define RESULT 2

void use(Lua::State& lua) {
#if LUAEMBED_CASE == GLOBAL
	(void)lua.variables.read<Lua::Options>("config");
#elif LUAEMBED_CASE == RESULT
	(void)lua.executeFunctionReturning<Lua::Options>("config");
#else
	lua.binding.function("f", [](int, Lua::Options) {});
#endif
}
