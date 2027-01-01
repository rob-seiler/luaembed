// Compile-fail check (CMakeLists.txt, luaembed_compile_fail_*): a script is
// stored under a string, a number, an enum or a bool; any other key type must
// stop the build.

#include <luaembed/State.hpp>

#include <map>
#include <optional>
#include <string>

void use(Lua::State& lua, LUAEMBED_MEMBER_TYPE key) {
	(void)lua.executeScript(key);
}
