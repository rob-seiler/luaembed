// Compile-fail check (CMakeLists.txt, luaembed_compile_fail_*): a misplaced
// Lua::Arguments must stop the build with a message that names the mistake.
// LUAEMBED_CASE picks one; CONTROL has to compile.

#include <luaembed/Bind.hpp>

#define CONTROL 0
#define NOT_LAST 1
#define CONSTRUCTOR 2

struct Sum {
	explicit Sum(Lua::Arguments args) : count(args.size()) {}
	int count;
};

void bind(Lua::State& lua) {
#if LUAEMBED_CASE == NOT_LAST
	lua.binding.function("f", [](Lua::Arguments, int) {});
#elif LUAEMBED_CASE == CONSTRUCTOR
	lua.binding.type<Sum>("Sum").constructor<Lua::Arguments>();
#else
	lua.binding.function("f", [](int, Lua::Arguments) {});
#endif
}
