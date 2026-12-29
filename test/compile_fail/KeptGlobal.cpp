// Compile-fail check (CMakeLists.txt, luaembed_compile_fail_kept_*): a member
// that only points at its value must not keep a global across runs.

#include <luaembed/StoringIsolatedRun.hpp>

#include <functional>
#include <optional>
#include <string>

struct Memory {
	LUAEMBED_MEMBER_TYPE member{};
};

template <>
struct Lua::Describe<Memory> {
	static constexpr auto globals = std::make_tuple(Lua::global("member", &Memory::member));
};

Lua::LuaError::Status run(Lua::State& lua, Memory& memory) {
	Lua::StoringIsolatedRun<Memory> run(lua, memory);
	return run.keep();
}
