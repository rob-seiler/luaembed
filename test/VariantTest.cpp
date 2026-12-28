#include <gtest/gtest.h>

#include <luaembed/Bind.hpp>
#include <luaembed/LuaRef.hpp>
#include <luaembed/State.hpp>

#include "TestSupport.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

// std::variant: pushes the alternative it holds, reads the one that fits.

namespace Lua {
namespace {

using Status = LuaError::Status;
using Setting = std::variant<std::monostate, bool, std::int64_t, double, std::string>;

static_assert(detail::is_borrowed_string_v<std::variant<int, std::string_view>>);
static_assert(!detail::is_borrowed_string_v<Setting>);
static_assert(!detail::is_bound_class_v<Setting>);

struct VarShape {
	virtual ~VarShape() = default;
	int id = 1;
};
struct VarCircle : VarShape {
	int radius = 2;
};

struct Device {
	Setting value;
	Setting echo(const Setting& v) const { return v; }
};

std::string kind(const std::variant<bool, int, std::string>& v) {
	const char* const names[] = {"boolean", "integer", "string"};
	return names[v.index()];
}

TEST(VariantTest, WritesTheHeldAlternative) {
	State lua(State::LibBase | State::LibMath);
	lua.variables.write("b", Setting(true));
	lua.variables.write("i", Setting(std::int64_t{7}));
	lua.variables.write("d", Setting(7.0));
	lua.variables.write("s", Setting(std::string("x\0y", 3)));
	lua.variables.write("n", Setting());
	EXPECT_EQ(lua.loadAndExecuteScript(R"(
		assert(b == true and s == "x\0y" and n == nil)
		assert(math.type(i) == "integer" and math.type(d) == "float")
	)"), Status::Ok);
}

TEST(VariantTest, ReadsTheAlternativeThatFits) {
	State lua(State::LibBase);
	ASSERT_EQ(lua.loadAndExecuteScript("b = false i = 3 d = 3.0 s = '3' t = {}"), Status::Ok);
	EXPECT_EQ(lua.variables.read<Setting>("b"), std::optional<Setting>(Setting(false)));
	EXPECT_EQ(lua.variables.read<Setting>("i"), std::optional<Setting>(Setting(std::int64_t{3})));
	EXPECT_EQ(lua.variables.read<Setting>("d"), std::optional<Setting>(Setting(3.0)));
	EXPECT_EQ(lua.variables.read<Setting>("s"), std::optional<Setting>(Setting(std::string("3"))));
	EXPECT_EQ(lua.variables.read<Setting>("missing"), std::optional<Setting>(Setting()));
	EXPECT_EQ(lua.variables.read<Setting>("t"), std::nullopt);
	EXPECT_EQ(lua_gettop(lua.getState()), 0);
}

TEST(VariantTest, NumberSubtypeDecidesWhateverTheOrder) {
	State lua(State::LibBase);
	ASSERT_EQ(lua.loadAndExecuteScript("i = 3 d = 3.0 f = 2.5"), Status::Ok);
	using FloatFirst = std::variant<double, int>;
	EXPECT_EQ(lua.variables.read<FloatFirst>("i").value().index(), 1U);
	EXPECT_EQ(lua.variables.read<FloatFirst>("d").value().index(), 0U);
	// Only one numeric alternative: it takes the other subtype if it fits.
	using IntOnly = std::variant<std::string, int>;
	EXPECT_EQ(lua.variables.read<IntOnly>("d"), std::optional<IntOnly>(IntOnly(3)));
	EXPECT_EQ(lua.variables.read<IntOnly>("f"), std::nullopt);
	using FloatOnly = std::variant<std::string, double>;
	EXPECT_EQ(lua.variables.read<FloatOnly>("i"), std::optional<FloatOnly>(FloatOnly(3.0)));
	// Out of range for the first integral alternative: the next one.
	ASSERT_EQ(lua.loadAndExecuteScript("big = 300"), Status::Ok);
	using Narrow = std::variant<std::uint8_t, std::int64_t>;
	EXPECT_EQ(lua.variables.read<Narrow>("big").value().index(), 1U);
}

TEST(VariantTest, TablesAndPaths) {
	State lua(State::LibBase);
	std::map<std::string, Setting> settings;
	settings["speed"] = 2.5;
	settings["mode"] = std::string("auto");
	lua.variables.writeTable("settings", settings);
	EXPECT_EQ((lua.variables.readTable<std::string, Setting>("settings")), settings);
	EXPECT_EQ(lua.variables["settings"]["mode"].get<Setting>(), Setting(std::string("auto")));
	const LuaRef table = lua.newTable().set("on", Setting(true)).set("none", Setting());
	EXPECT_EQ(table.field<Setting>("on"), std::optional<Setting>(Setting(true)));
	EXPECT_TRUE(table.field("none").isNil());
}

TEST(VariantTest, ParametersResultsAndProperties) {
	State lua(State::LibBase | State::LibString);
	auto mt = lua.binding.type<Device>("Device");
	mt.constructor<>();
	mt.property<&Device::value>("value");
	mt.method<&Device::echo>("echo");
	lua.binding.function<&kind>("kind");
	EXPECT_EQ(lua.loadAndExecuteScript(R"(
		local d = Device()
		assert(d.value == nil)
		d.value = "on" assert(d.value == "on")
		d.value = 5 assert(d.value == 5)
		d.value = nil assert(d.value == nil)
		assert(d:echo(1.5) == 1.5 and d:echo() == nil)
		assert(kind(true) == "boolean" and kind(2) == "integer" and kind("2") == "string")
		local ok, msg = pcall(kind, {})
		assert(not ok and msg:find("boolean, integer or string expected, got table", 1, true), msg)
		ok, msg = pcall(kind)
		assert(not ok and msg:find("got no value", 1, true), msg)
	)"), Status::Ok);
}

TEST(VariantTest, FunctionCallsFromTheHost) {
	State lua(State::LibBase);
	ASSERT_EQ(lua.loadAndExecuteScript("function twice(v) return v, v end"), Status::Ok);
	EXPECT_EQ(lua.executeFunctionReturning<Setting>("twice", Setting(true)),
	          std::optional<Setting>(Setting(true)));
}

TEST(VariantTest, BoundClassesAndRefs) {
	State lua(State::LibBase);
	auto shape = lua.binding.type<VarShape>("VarShape");
	shape.sharedConstructor<>();
	auto circle = lua.binding.type<VarCircle>("VarCircle");
	circle.sharedConstructor<>();
	circle.base<VarShape>();
	ASSERT_EQ(lua.loadAndExecuteScript("s = VarShape() c = VarCircle() t = {} i = 1"), Status::Ok);

	using Shape = std::variant<std::shared_ptr<VarCircle>, std::shared_ptr<VarShape>>;
	EXPECT_EQ(lua.variables.read<Shape>("c").value().index(), 0U);
	EXPECT_EQ(lua.variables.read<Shape>("s").value().index(), 1U);
	EXPECT_EQ(lua.variables.read<Shape>("t"), std::nullopt);

	// nil goes to std::monostate, not to an empty shared_ptr before it.
	using MaybeShape = std::variant<std::shared_ptr<VarShape>, std::monostate>;
	EXPECT_EQ(lua.variables.read<MaybeShape>("missing").value().index(), 1U);

	// LuaRef takes only what no other alternative does.
	using Any = std::variant<LuaRef, int>;
	EXPECT_EQ(lua.variables.read<Any>("i").value().index(), 1U);
	EXPECT_EQ(lua.variables.read<Any>("t").value().index(), 0U);

	VarShape external;
	external.id = 9;
	lua.variables.write("e", std::variant<int, std::reference_wrapper<VarShape>>(std::ref(external)));
	const auto e = lua.variables.read<std::reference_wrapper<VarShape>>("e");
	ASSERT_TRUE(e.has_value());
	EXPECT_EQ(&e->get(), &external);
}

int pickText(const std::string&) { return 1; }
int pickNumber(const std::variant<int, double>&) { return 2; }

TEST(VariantTest, OverloadsRankTheBestAlternative) {
	State lua(State::LibBase | State::LibString);
	lua.binding.function<&pickText, &pickNumber>("pick");
	EXPECT_EQ(lua.loadAndExecuteScript(R"(
		assert(pick("a") == 1 and pick(1) == 2 and pick(1.5) == 2)
		local ok, msg = pcall(pick, {})
		assert(not ok and msg:find("integer|number", 1, true), msg)
	)"), Status::Ok);
}

} // namespace
} // namespace Lua
