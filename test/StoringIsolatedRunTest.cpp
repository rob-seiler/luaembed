#include <gtest/gtest.h>

#include <luaembed/Bind.hpp>
#include <luaembed/StoringIsolatedRun.hpp>

#include "TestSupport.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <variant>

struct KeptMemory {
	double mean = 10.0;
	int parts = 0;
	std::optional<std::string> note;
	std::variant<std::int64_t, std::string> last;
	Lua::Value script;
};

template <>
struct Lua::Describe<KeptMemory> {
	static constexpr auto globals = std::make_tuple(
		Lua::global("mean", &KeptMemory::mean), Lua::global("parts", &KeptMemory::parts),
		Lua::global("note", &KeptMemory::note), Lua::global("last", &KeptMemory::last),
		Lua::global("static", &KeptMemory::script));
};

struct KeptSmall {
	Lua::Value data;
};

template <>
struct Lua::Describe<KeptSmall> {
	static constexpr auto globals = std::make_tuple(Lua::global("data", &KeptSmall::data));
	static constexpr Lua::KeepLimits limits{3, 2, 10};
};

struct KeptRef {
	Lua::LuaRef any;
};

template <>
struct Lua::Describe<KeptRef> {
	static constexpr auto globals = std::make_tuple(Lua::global("any", &KeptRef::any));
};

struct KeptObject {
	int id = 4;
};

struct KeptShared {
	std::shared_ptr<KeptObject> object;
};

template <>
struct Lua::Describe<KeptShared> {
	static constexpr auto globals = std::make_tuple(Lua::global("object", &KeptShared::object));
};

namespace Lua {
namespace {

using Status = LuaError::Status;

LuaRef compileKept(State& lua, const std::string& code) {
	std::optional<LuaRef> chunk = lua.load(code, "=run");
	if (!chunk) throw std::runtime_error("does not compile: " + code);
	return *chunk;
}

template <typename T>
Status runAndKeep(State& lua, T& memory, const std::string& code) {
	StoringIsolatedRun<T> run(lua, memory);
	const Status status = run.execute(compileKept(lua, code));
	return status == Status::Ok ? run.keep() : status;
}

TEST(StoringIsolatedRunTest, HandsGlobalsOn) {
	State lua(State::LibBase);
	KeptMemory memory;
	const LuaRef chunk = compileKept(lua, R"(
		static = static or { list = {} }
		parts = parts + 1
		mean = mean + 0.5
		note = "run " .. parts
		last = parts == 2 and "two" or parts
		static.list[parts] = parts * 10
		other = (other or 0) + 1
		return other
	)");
	for (int i = 0; i < 3; ++i) {
		StoringIsolatedRun run(lua, memory);
		EXPECT_EQ(run.executeReturning<int>(chunk), std::optional<int>(1)); // not kept: fresh
		EXPECT_EQ(run.keep(), Status::Ok);
		if (i == 1) { EXPECT_EQ(std::get<std::string>(memory.last), "two"); }
	}
	EXPECT_EQ(memory.parts, 3);
	EXPECT_EQ(memory.mean, 11.5);
	EXPECT_EQ(memory.note, std::optional<std::string>("run 3"));
	EXPECT_EQ(std::get<std::int64_t>(memory.last), 3);
	EXPECT_EQ(memory.script.get("list").get(2).get<int>(), 20);
	EXPECT_EQ(lua.variables.read<int>("parts"), std::nullopt);
	EXPECT_EQ(lua_gettop(lua.getState()), 0);

	memory = {};
	EXPECT_EQ(runAndKeep(lua, memory, "assert(static == nil and parts == 0) parts = 7"), Status::Ok);
	EXPECT_EQ(memory.parts, 7);
}

TEST(StoringIsolatedRunTest, NothingChangesWithoutKeep) {
	State lua(State::LibBase);
	KeptMemory memory;
	ASSERT_EQ(runAndKeep(lua, memory, "static = { n = 1 }"), Status::Ok);
	{
		StoringIsolatedRun run(lua, memory);
		EXPECT_EQ(run.execute(compileKept(lua, "parts = 5 static.n = 2")), Status::Ok);
	}
	EXPECT_EQ(memory.parts, 0);
	EXPECT_EQ(memory.script.get("n").get<int>(), 1);
}

TEST(StoringIsolatedRunTest, KeepIsAllOrNothingAndNamesTheGlobal) {
	State lua(State::LibBase);
	auto owned = std::make_unique<MemoryLogger>();
	const MemoryLogger* logger = owned.get();
	lua.diagnostics.setLogger(std::move(owned));
	KeptMemory memory;
	EXPECT_EQ(runAndKeep(lua, memory, "mean = 1 parts = 'x' static = 1"), Status::ResultTypeMismatch);
	EXPECT_EQ(memory.mean, 10.0);
	EXPECT_TRUE(memory.script.getType() == Type::Nil);
	ASSERT_FALSE(logger->entries().empty());
	EXPECT_NE(logger->entries().back().message.find("'parts': number expected, got string"),
	          std::string::npos) << logger->entries().back().message;
	EXPECT_EQ(runAndKeep(lua, memory, "parts = nil"), Status::ResultTypeMismatch);
	EXPECT_EQ(lua_gettop(lua.getState()), 0);
}

TEST(StoringIsolatedRunTest, ThrowingHandlerLeavesTheStructAlone) {
	State lua(State::LibBase);
	lua.diagnostics.setErrorHandler(std::make_unique<ThrowHandler>());
	KeptMemory memory;
	{
		StoringIsolatedRun run(lua, memory);
		EXPECT_EQ(run.execute(compileKept(lua, "mean = 1 static = print")), Status::Ok);
		EXPECT_THROW((void)run.keep(), LuaException);
		EXPECT_EQ(lua_gettop(lua.getState()), 0);
		EXPECT_EQ(run.execute(compileKept(lua, "static = 'fixed'")), Status::Ok);
		EXPECT_EQ(run.keep(), Status::Ok); // the run goes on
	}
	EXPECT_EQ(memory.mean, 1.0);
	EXPECT_EQ(memory.script.get<std::string>(), "fixed");
}

TEST(StoringIsolatedRunTest, ValueKeepsTextNumbersAndKeysExactly) {
	State lua(State::LibBase | State::LibMath);
	KeptMemory memory;
	ASSERT_EQ(runAndKeep(lua, memory, R"(
		static = { i = 3, f = 3.0, z = "a\0b", [true] = 1, [2.5] = 2, no = false, nan = 0/0, big = math.maxinteger }
	)"), Status::Ok);
	EXPECT_EQ(runAndKeep(lua, memory, R"(
		assert(math.type(static.i) == "integer" and math.type(static.f) == "float")
		assert(static.z == "a\0b" and static[true] == 1 and static[2.5] == 2 and static.no == false)
		assert(static.nan ~= static.nan and static.big == math.maxinteger)
	)"), Status::Ok);
	EXPECT_EQ(runAndKeep(lua, memory, "static = math"), Status::ResultTypeMismatch); // a stand-in
}

TEST(StoringIsolatedRunTest, NilForgetsAnOptionalValue) {
	State lua(State::LibBase);
	KeptMemory memory;
	ASSERT_EQ(runAndKeep(lua, memory, "static = 1 note = 'n'"), Status::Ok);
	ASSERT_EQ(runAndKeep(lua, memory, "static = nil note = nil"), Status::Ok);
	EXPECT_EQ(memory.script.getType(), Type::Nil);
	EXPECT_EQ(memory.note, std::nullopt);
}

TEST(StoringIsolatedRunTest, ValueRefusesWhatIsNoPlainData) {
	State lua(State::LibBase | State::LibCoroutine | State::LibString);
	auto owned = std::make_unique<MemoryLogger>();
	const MemoryLogger* logger = owned.get();
	lua.diagnostics.setLogger(std::move(owned));
	auto mt = lua.binding.type<KeptObject>("KeptObject");
	mt.constructor<>();
	KeptMemory memory;
	const std::pair<const char*, const char*> cases[] = {
		{"static = print", "'static': cannot keep a function"},
		{"static = { a = { b = print } }", "cannot keep a function"},
		{"static = { [print] = 1 }", "cannot keep a function"},
		{"static = KeptObject()", "cannot keep a userdata"},
		{"static = coroutine.create(print)", "cannot keep a thread"},
		{"static = setmetatable({}, {})", "cannot keep a table with a metatable"},
		{"static = { [{}] = 1 }", "cannot keep a table used as a key"},
		{"static = {} static.self = static", "nested deeper than 8 levels (or cyclic)"},
		{"static = {} for i = 1, 1001 do static[i] = i end", "more than 1000 table entries"},
		{"local s = ('x'):rep(40000) static = { s, s }", "more than 65536 bytes of text"},
	};
	for (const auto& [code, message] : cases) {
		EXPECT_EQ(runAndKeep(lua, memory, code), Status::ResultTypeMismatch) << code;
		ASSERT_FALSE(logger->entries().empty()) << code;
		EXPECT_NE(logger->entries().back().message.find(message), std::string::npos)
			<< logger->entries().back().message;
		EXPECT_EQ(memory.script.getType(), Type::Nil) << code;
		EXPECT_EQ(lua_gettop(lua.getState()), 0) << code;
	}
	EXPECT_EQ(runAndKeep(lua, memory, "static = {} for i = 1, 1000 do static[i] = i end"), Status::Ok);
}

TEST(StoringIsolatedRunTest, LimitsOfTheDescription) {
	State lua(State::LibBase);
	KeptSmall small;
	EXPECT_EQ(runAndKeep(lua, small, "data = { 1, { 2 } }"), Status::Ok);
	EXPECT_EQ(runAndKeep(lua, small, "data = { 1, 2, 3, 4 }"), Status::ResultTypeMismatch);
	EXPECT_EQ(runAndKeep(lua, small, "data = { { {} } }"), Status::ResultTypeMismatch);
	EXPECT_EQ(runAndKeep(lua, small, "data = '12345678901'"), Status::ResultTypeMismatch);
	EXPECT_EQ(runAndKeep(lua, small, "data = '1234567890'"), Status::Ok);
}

TEST(StoringIsolatedRunTest, LuaRefKeepsAnything) {
	State lua(State::LibBase);
	KeptRef memory;
	const LuaRef chunk = compileKept(lua, R"(
		if any == nil then
			local n = 0
			any = function() n = n + 1 return n end
		end
		return any()
	)");
	for (int i = 1; i <= 3; ++i) {
		StoringIsolatedRun run(lua, memory);
		EXPECT_EQ(run.executeReturning<int>(chunk), std::optional<int>(i));
		EXPECT_EQ(run.keep(), Status::Ok);
	}
}

TEST(StoringIsolatedRunTest, SharedObjects) {
	State lua(State::LibBase);
	auto mt = lua.binding.type<KeptObject>("KeptObject");
	mt.sharedConstructor<>();
	mt.property<&KeptObject::id>("id");
	KeptShared memory;
	ASSERT_EQ(runAndKeep(lua, memory, "object = KeptObject() object.id = 8"), Status::Ok);
	ASSERT_NE(memory.object, nullptr);
	EXPECT_EQ(memory.object->id, 8);
	EXPECT_EQ(runAndKeep(lua, memory, "assert(object.id == 8) object = nil"), Status::Ok);
	EXPECT_EQ(memory.object, nullptr);
}

TEST(StoringIsolatedRunTest, KeptDataOutlivesTheState) {
	KeptMemory memory;
	{
		State lua(State::LibBase);
		ASSERT_EQ(runAndKeep(lua, memory, "static = { a = { 'x' } }"), Status::Ok);
	}
	State other(State::LibBase);
	EXPECT_EQ(runAndKeep(other, memory, "assert(static.a[1] == 'x')"), Status::Ok);
}

} // namespace
} // namespace Lua
