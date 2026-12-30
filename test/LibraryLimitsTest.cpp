#include <gtest/gtest.h>

#include <luaembed/State.hpp>

#include "TestSupport.hpp"

#include <atomic>
#include <chrono>
#include <string>
#include <thread>

// Budget and interrupt() in library functions that loop in C without
// executing VM instructions (extern/lua/metering.cmake).

namespace Lua {
namespace {

using Status = LuaError::Status;

struct Script {
	const char* name;
	const char* source;
};

// Each runs for minutes to years when nothing stops it.
const Script kEndless[] = {
	{"move", "table.move({}, 1, 10^15 // 1 | 0, 2)"},
	{"moveToOtherTable", "table.move({}, 1, 10^15 // 1 | 0, 1, {})"},
	{"insert", "table.insert(huge(10^15 // 1 | 0), 1, 0)"},
	{"remove", "table.remove(huge(10^15 // 1 | 0), 1)"},
	{"sortWithCFunction", "table.sort(huge((1 << 31) - 2), rawequal)"},
	{"findBacktracking", "local s = ('a'):rep(3000); s:find('.-.-.-.-b')"},
	{"matchGreedy", "local s = ('a'):rep(3000); s:match('.*.*.*.*b')"},
	{"gmatch", "local s = ('a'):rep(3000); for _ in s:gmatch('.-.-.-.-b') do end"},
	{"gsub", "local s = ('a'):rep(3000); s:gsub('.-.-.-.-b', '')"},
	{"balance", "local s = ('('):rep(4000000); s:find('%b()')"},
	{"longSet", "local s = ('a'):rep(4000000); s:find('[' .. ('b'):rep(4000000) .. ']')"},
	{"frontier", "local s = ('a'):rep(4000000); s:find('%f[' .. ('b'):rep(4000000) .. ']')"},
	{"longLiteral", "local s = ('a'):rep(4000000); s:find(('a'):rep(2000000) .. '[b]')"},
	{"backReference", "local s = ('a'):rep(4000000); s:find('^(.-)%1b')"},
	{"plainFind", "local s = ('a'):rep(6000000); s:find(('a'):rep(3000000) .. 'b', 1, true)"},
	{"emptyReplacement", "local s = ('a'):rep(2000000); s:gsub('()', ('%2'):rep(2000000):gsub('2', '1'))"},
};

struct LibraryLimits : ::testing::TestWithParam<Script> {
	State lua{State::LibBase | State::LibString | State::LibTable};

	LibraryLimits() {
		lua.diagnostics.installLogger<MemoryLogger>();
		lua.loadAndExecuteScript(
			"function huge(n) return setmetatable({}, { __len = function() return n end }) end");
	}
};

INSTANTIATE_TEST_SUITE_P(Functions, LibraryLimits, ::testing::ValuesIn(kEndless),
                         [](const auto& info) { return std::string(info.param.name); });

TEST_P(LibraryLimits, BudgetStopsIt) {
	lua.limits.setInstructionBudget(100000);
	EXPECT_EQ(lua.loadAndExecuteScript(GetParam().source), Status::BudgetExceeded);
	EXPECT_EQ(lua.loadAndExecuteScript("x = ('abc'):find('c')"), Status::Ok); // usable afterwards
}

TEST_P(LibraryLimits, PcallDoesNotKeepItRunning) {
	lua.limits.setInstructionBudget(100000);
	const std::string source = std::string("while true do pcall(function() ") + GetParam().source + " end) end";
	EXPECT_EQ(lua.loadAndExecuteScript(source.c_str()), Status::BudgetExceeded);
}

TEST_P(LibraryLimits, InterruptStopsItWithoutBudget) {
	lua.limits.setInterruptible(true);
	std::atomic<bool> done{false};
	std::thread watchdog([&] {
		// Repeated: a request before the call has started is dropped.
		while (!done) {
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
			lua.limits.interrupt();
		}
	});
	const Status status = lua.loadAndExecuteScript(GetParam().source);
	done = true;
	watchdog.join();
	EXPECT_EQ(status, Status::Interrupted);
}

struct LibraryLimitsTest : ::testing::Test {
	State lua{State::LibBase | State::LibString | State::LibTable | State::LibCoroutine};
	MemoryLogger& log = lua.diagnostics.installLogger<MemoryLogger>();
};

TEST_F(LibraryLimitsTest, MessageHasTheScriptPosition) {
	lua.limits.setInstructionBudget(10000);
	EXPECT_EQ(lua.loadAndExecuteScript("\ntable.move({}, 1, 10^15 // 1 | 0, 2)"), Status::BudgetExceeded);
	ASSERT_FALSE(log.entries().empty());
	const std::string message = log.entries().back().message.raw();
	EXPECT_NE(message.find(":2: instruction budget exceeded"), std::string::npos) << message;
}

TEST_F(LibraryLimitsTest, CountsAgainstTheSameBudget) {
	lua.limits.setInstructionBudget(100000);
	// 60000 moved elements fit once, not twice; each call starts afresh.
	const char* once = "local t = {} table.move(t, 1, 60000, 2)";
	EXPECT_EQ(lua.loadAndExecuteScript(once), Status::Ok);
	EXPECT_EQ(lua.loadAndExecuteScript(once), Status::Ok);
	EXPECT_EQ(lua.loadAndExecuteScript("local t = {} for _ = 1, 2 do table.move(t, 1, 60000, 2) end"),
	          Status::BudgetExceeded);
}

TEST_F(LibraryLimitsTest, WorksInCoroutines) {
	lua.limits.setInstructionBudget(100000);
	EXPECT_EQ(lua.loadAndExecuteScript(
		"coroutine.wrap(function() table.move({}, 1, 10^15 // 1 | 0, 2) end)()"), Status::BudgetExceeded);
}

TEST_F(LibraryLimitsTest, NothingIsCountedWithoutLimits) {
	EXPECT_EQ(lua.loadAndExecuteScript("table.move({}, 1, 300000, 2)"), Status::Ok);
	lua.limits.interrupt(); // no effect: not interruptible
	EXPECT_EQ(lua.loadAndExecuteScript("table.move({}, 1, 300000, 2)"), Status::Ok);
}

TEST_F(LibraryLimitsTest, UserCountHookIsNotCalledForSteps) {
	int calls = 0;
	lua.diagnostics.registerDebugHook([&calls](State&, const DebugInfo&) { ++calls; }, MaskCount, 1000);
	lua.limits.setInstructionBudget(1000000);
	EXPECT_EQ(lua.loadAndExecuteScript("table.move({}, 1, 300000, 2)"), Status::Ok);
	EXPECT_EQ(calls, 0);
}

TEST_F(LibraryLimitsTest, RepeatingAnEmptyString) {
	// Lua 5.4 loops n times for it.
	EXPECT_EQ(lua.loadAndExecuteScript("x = (''):rep(10^15 // 1 | 0) == ''"), Status::Ok);
	EXPECT_TRUE(readVar<bool>(lua, "x"));
}

TEST_F(LibraryLimitsTest, ResultsAndErrorsAreThoseOfLua) {
	lua.limits.setInstructionBudget(10000000);
	const Status status = lua.loadAndExecuteScript(R"lua(
		local function fails(message, f, ...)
			local ok, e = pcall(f, ...)
			assert(not ok and e:find(message, 1, true), e)
		end
		local big = ("x"):rep(20000)

		-- patterns
		assert(("key = value"):match("^(%w+)%s*=%s*(%w+)$") == "key")
		assert(select("#", ("a,b,,c"):gsub(",", ";")) == 2)
		assert((big .. "y"):find("x-y") == 1 and (big .. "y"):match("x*y") == big .. "y")
		assert(("f(a(b)c)d"):match("%b()") == "(a(b)c)")
		assert(("THE (quick) fox"):find("%f[%a]%a+%f[%A]", 5) == 6)
		assert((big .. "-" .. big):match("^(x*)%-%1$") == big)
		assert(("abc"):gsub("%w", "%0%0") == "aabbcc")
		assert(("abc"):gsub("", "-") == "-a-b-c-")
		assert(("hello"):gsub("l", { l = "L" }) == "heLLo")
		assert(("x^2"):find("^", 1, true) == 2)
		assert((big .. big .. "z"):find(big .. "z", 1, true) == 20001)
		assert(not big:find(big .. "z", 1, true))
		local n = 0
		for k, v in ("a=1, b=2"):gmatch("(%w+)=(%w+)") do n = n + 1 end
		assert(n == 2)
		fails("malformed pattern (missing ']')", string.find, "a", "[a")
		fails("pattern too complex", string.match, big, ("(x)"):rep(1) .. (".-"):rep(300) .. "b")
		fails("invalid capture index %2", string.gsub, "alo", ".", "%2")

		-- tables
		local t = table.move({1, 2, 3}, 1, 3, 2)
		assert(table.concat(t, ",") == "1,1,2,3")
		table.insert(t, 1, 0)
		assert(table.concat(t, ",") == "0,1,1,2,3" and table.remove(t, 1) == 0 and #t == 4)
		fails("position out of bounds", table.insert, {1, 2, 3}, 6, 0)
		local r = {}
		for i = 1, 5000 do r[i] = (i * 7919) % 5003 end
		table.sort(r)
		for i = 2, #r do assert(r[i - 1] <= r[i]) end
		table.sort(r, function(a, b) return a > b end)
		for i = 2, #r do assert(r[i - 1] >= r[i]) end
		fails("attempt to compare", table.sort, {1, "x", 2})
		fails("invalid value (nil) at index 2 in table for 'concat'", table.concat, {1, nil, 3}, ",", 1, 3)

		-- metamethods
		local seen = 0
		local proxy = setmetatable({}, {
			__index = function(_, i) seen = seen + 1; return i * 10 end,
			__len = function() return 3 end,
		})
		assert(table.concat(table.move(proxy, 1, 3, 1, {}), ",") == "10,20,30" and seen == 3)
	)lua");
	EXPECT_EQ(status, Status::Ok) << (log.entries().empty() ? std::string{} : log.entries().back().message.raw());
}

} // namespace
} // namespace Lua
