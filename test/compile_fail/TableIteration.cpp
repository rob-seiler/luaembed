// Compile-fail check (CMakeLists.txt, luaembed_compile_fail_*): iterating
// borrowed strings must stop the build; the value is popped before the loop
// body runs. The control (std::string) has to compile.

#include <luaembed/LuaRef.hpp>

#include <cstddef>
#include <string>
#include <string_view>

std::size_t use(const Lua::LuaRef& table) {
	std::size_t size = 0;
	for (auto [key, value] : table.fields<LUAEMBED_MEMBER_TYPE, int>()) size += key.size();
	return size;
}
