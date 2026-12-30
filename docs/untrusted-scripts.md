# Limits, policies and untrusted scripts

Scripts written by users of your application — a plant operator, a modder,
a customer — have to be stoppable, bounded in time and memory, and kept
away from what the host does not want to expose. LuaEmbed provides the
building blocks: execution limits (`state.limits`), construction-time rules
(`State::Policy`) and a custom allocator. None of them is a sandbox on its
own; [the checklist below](#running-untrusted-scripts) shows how they fit
together.

## Execution limits

```c++
Lua::State lua(Lua::State::LibBase | Lua::State::LibString);

lua.limits.setInstructionBudget(1'000'000); // per call, 0 = off
lua.limits.setMemoryLimit(8 << 20);         // bytes, 0 = unlimited
lua.limits.memoryUsed();
lua.limits.setInterruptible(true);          // let interrupt() stop calls

// From a UI thread, a watchdog, ...:
lua.limits.interrupt();
```

A call stopped by a limit fails like any other: the status is returned and
the error goes to the logger and handler (see
[error handling](error-handling.md)).

| Limit | Status | Message |
|---|---|---|
| `interrupt()` | `Interrupted` | `script interrupted` |
| instruction budget | `BudgetExceeded` | `instruction budget exceeded` |
| memory limit | `MemoryError` | `not enough memory` |

The limits apply to protected execution: `loadAndExecuteScript`,
`executeScript`, `executeFunction` and everything a script calls from
there, including bound C++ functions that call back into Lua. The budget
and the interrupt flag are reset at the start of each outermost call. A
call that was stopped reports the stop even if a script `pcall` caught the
error and the call then returned normally.

Turning a failed call's error object into the message runs its
`__tostring` metamethod, if any, under the limits as well (with a fresh
budget). If that is stopped or fails too, the message becomes
`(error object is a table value)`.

Limitation: Lua runs finalizers (`__gc` metamethods) with hooks disabled,
so neither the budget nor `interrupt()` can stop a script finalizer that
loops forever, wherever the collection runs (inside a call, in
`collectGarbage()`, or when the state is closed). A script that can call
`setmetatable` can install one; to rule this out, set
`StatePolicy::refuseFinalizers` (see [Policies](#policies)), run the
script in an `IsolatedRun` (which refuses them by default), or remove
`setmetatable` (`excludedFunctions`) — or accept that an endless
finalizer hangs the thread that collects or closes the state.

### Instruction budget

The budget counts VM instructions of the outermost call, nested calls and
coroutines included. It is checked every 1000 instructions (or fewer for a
smaller budget), so a call may run up to one step past it. Once exceeded,
the call keeps failing at the next instruction — a script cannot catch the
error with `pcall` and carry on.

Some library functions loop in C, without VM instructions: pattern matching
and plain search (`find`, `match`, `gmatch`, `gsub`), `table.move`, `insert`,
`remove`, `concat` and `sort`. LuaEmbed builds Lua with step counters in
them: a pattern item tried or a table element moved or compared counts like
an instruction, and every 1000 steps the budget and `interrupt()` are
checked. So `s:find(".-.-.-.-b")` or `table.move({}, 1, 10^15 // 1 | 0, 2)` is
stopped like an endless loop. Results and errors are those of Lua. A `gsub`
over 1 MB of text spends a budget of about a million: choose it accordingly.

Other library functions are not counted. Their time is bounded by the size of
their arguments and results (`upper`, `rep`, `string.format`, ...), so set a
memory limit as well.

The budget needs a count hook, and any count hook makes Lua check every
instruction, whatever the interval: expect roughly 25–35 % on tight loops.
Scripts that mostly wait in host functions barely notice it. The budget
also serves `interrupt()`.

Finalizers (`__gc`) run when the collector gets to them, which can be
during a later call: a finalizer left behind by one run then spends the next
run's budget, so the same run can pass or fail depending on what ran before.
When runs must be reproducible, collect between them; the collection is
host-side and spends no budget:

```c++
lua.executeFunction("evaluate");
lua.collectGarbage(); // finalizers of this run run now, not in the next one
```

An [`IsolatedRun`](#isolated-runs) does this in its destructor.

`collectGarbage` frees only what is already unreachable. It is no safety
mechanism for C++ memory Lua still refers to; `ArrayView` invalidation is.

### Memory limit

LuaEmbed counts every allocation of a `State` it created, including the
buffers of long strings that Lua's own `collectgarbage("count")` leaves out.
An allocation that would exceed the limit fails after an emergency garbage
collection, and the call ends with `MemoryError`. The state stays usable.

Host-side API calls (`variables.write`, bindings, ...) are counted but
never refused: Lua cannot report a failed allocation outside a protected
call except by aborting the process. Usage can therefore exceed the limit
while the host works on the state; the next script call is limited again.

Coroutines need care with a memory limit. `LuaRef`, table paths starting at
one, `std::function` parameters and a `State` captured by a bound function
work on the VM's main thread, also while a coroutine calls the function. If
the limit refuses an allocation there, the coroutine cannot catch the error:

- In a coroutine the script started, the whole call fails; on Lua 5.4 the
  script may also see a wrong status or message.
- In a coroutine the host runs (a `State` around `lua_newthread`), Lua aborts
  the process.

So with a memory limit, either leave `LibCoroutine` out, the simplest choice
for untrusted scripts, or let the bound functions a coroutine may call
allocate only through the `State&` they receive.

A `State` that wraps a coroutine of a VM LuaEmbed does not own installs its
counting allocator on the first `setMemoryLimit`. When the last wrapper of
that VM goes away, the VM keeps running: on Lua 5.4 its own allocator is
put back; on Lua 5.5 the counting allocator stays in place, without a
limit, because long strings created meanwhile free their buffers through
it. It goes away with the VM (`lua_close`). A warning function the host
had set before a warning logger was installed cannot be restored (Lua has
no `lua_getwarnf`): the VM gets the default one back, which starts off
(`warn("@on")`), and the host has to set its own again.

### Interrupt

`interrupt()` has an effect only on a `State` with `setInterruptible(true)`
or an instruction budget; without either, the script runs on. Call
`setInterruptible(true)` from the thread that runs the `State`. It costs
the same as a budget (see above).

`interrupt()` is the one member of `State` that may be called from another
thread (the `State` must outlive the call). It only sets a flag; LuaEmbed's
hook, running on the thread that executes the script, checks it every 1000
instructions (or steps of a [library function](#instruction-budget)) and stops the call — also inside `pcall` — with `Interrupted`.
When no call is running it does nothing: the next call starts normally, so
a "Stop" button pressed a moment too late does not cancel the next script.

A coroutine stuck in a loop without yielding is reached only if it was
created while that hook was active (coroutines inherit the hook of the
thread that created them). Conversely, a coroutine keeps the hook for its
whole life, also after it is switched off.

Limitation: a coroutine keeps the count hook it was created with. A budget
or interrupt set (or changed) after its creation does not reach it, and a
coroutine created while no hook was active is not limited at all.

### Debug hooks

Lua has a single hook per state. LuaEmbed installs one internal hook that
serves `diagnostics.registerDebugHook`, the instruction budget and the
interrupt together, and removes it when none is needed — any active hook
slows down every instruction. A user count hook keeps its interval. See
[Debug hooks](error-handling.md#debug-hooks) for how to write one.

## Policies

```c++
Lua::State::Policy policy;
policy.binaryChunks = false;          // text chunks only
policy.restrictedBaseLibrary = true;  // no dofile/loadfile
policy.refuseFinalizers = true;       // setmetatable rejects __gc
policy.excludedFunctions = {"math.random", "math.randomseed"};

Lua::State lua(Lua::State::LibBase | Lua::State::LibString, policy);
```

The policy is fixed for the life of the state and also applies to
libraries opened later with `openLibrary`. `preloadLibrary` leaves the base
library out under any of these restrictions, since `require("_G")` would open it
without the policy.

- **`binaryChunks = false`**: precompiled chunks are rejected with a
  `SyntaxError` ("attempt to load a binary chunk"). Crafted bytecode can
  crash the VM; Lua does not verify it. Covered are LuaEmbed's loaders
  (`loadAndExecuteScript`, `loadScript`, `Registry`) and the base library's
  `load`, `loadfile` and `dofile`. Not covered: `require` (package
  searchers) — do not open `LibPackage` for untrusted scripts.
- **`restrictedBaseLibrary = true`**: `dofile` and `loadfile` (file access)
  are removed, `load` accepts text chunks only. `print`, `pcall`, `pairs`,
  `setmetatable`, ... stay.
- **`refuseFinalizers = true`**: the base library's `setmetatable` raises
  for a metatable with `__gc`, so a script cannot install a finalizer that
  no budget or interrupt could stop. Metatables set from C++ (bound
  classes) are not affected. It covers the base library's
  function only: `debug.setmetatable` installs any metatable, so do not
  open `debug` for such scripts.
- **`excludedFunctions`**: single library functions removed whenever their
  library is opened — `"math.random"`, `"os.execute"`, or a base function
  without prefix (`"collectgarbage"`). Use it when a script needs a library
  but not all of it; for instance, evaluation scripts that must give the
  same result on every run get no `math.random`. A name that does not exist
  throws `std::invalid_argument` when its library is opened (after the
  other names are removed), so a typo does not go unnoticed. `preloadLibrary` leaves an affected library out.
  The list removes, it does not restrict: when a capability has several
  ways in (writing files: `io.open` with `"w"`, `io.output`, `os.remove`,
  ...), bind a function of your own instead, such as a read-only
  `readFile`.

## Custom allocator

<!-- snippet-prelude
extern int myPool;
extern Lua::State::Policy policy;
-->
```c++
void* poolAlloc(void* ud, void* ptr, size_t osize, size_t nsize); // a lua_Alloc

Lua::State lua(Lua::State::LibBase, &poolAlloc, &myPool);
Lua::State restricted(Lua::State::LibBase, &poolAlloc, &myPool, policy); // with a policy
```

The allocator follows the [`lua_Alloc`](https://www.lua.org/manual/5.5/manual.html#lua_Alloc)
contract; its user data must stay valid until the state is closed. The
memory limit works on top of it. A state with a custom allocator gets the
same panic handler and default warning output as one without.

### Pool allocator

`Lua::PoolAllocator` (`<luaembed/PoolAllocator.hpp>`) is a ready-made
allocator for this constructor. Blocks up to 256 bytes (tables, closures,
short strings) come from free lists per 16-byte size class, carved from
64 KiB regions; larger blocks go to `malloc`. On allocation-heavy scripts it
is 2-3x faster than the C runtime's allocator on Windows (`bench/alloc`).

```c++
Lua::PoolAllocator pool(1 << 20); // optional: reserve 1 MiB up front
Lua::State lua(Lua::State::LibBase, &Lua::PoolAllocator::allocate, &pool);
```

- The pool must outlive the state; use one pool per VM.
- Freed blocks are reused, but the regions go back to the system only when
  the pool is destroyed: a script that once needed much memory keeps it
  reserved. `reservedBytes()` reports the size of the regions.
- The memory limit counts what Lua allocates, not what the pool reserves.

## Running untrusted scripts

A reasonable starting point:

- **Libraries:** open only what scripts need. Never `LibDebug` (reaches
  into everything), `LibIO`/`LibOS` (files, processes, exit) or
  `LibPackage` (native modules, files). `LibString`, `LibTable`, `LibMath`,
  `LibUTF8` are fine. Leave `LibCoroutine` out when you set a
  [memory limit](#memory-limit).
- **Policy:** `binaryChunks = false`, `restrictedBaseLibrary = true`,
  `refuseFinalizers = true`.
- **Limits:** an instruction budget and a memory limit for every call, and
  `interrupt()` wired to the host's stop button or watchdog. Call
  `setInterruptible(true)` (or set an instruction budget) on every state
  whose scripts must be stoppable — without it, `interrupt()` has no
  effect.
- **Bindings:** a script can call everything you bind. Bind a narrow API,
  check arguments, and treat values coming from scripts as untrusted.
  LuaEmbed's own metamethods are safe to call with any arguments (the
  metatables of bound classes are hidden from `getmetatable`, but
  `debug.getmetatable` reaches them): `__gc` only destroys when Lua's
  garbage collector runs it as the finalizer. A script finalizer that
  still holds an object, or a reference to a member of it, after its
  owner was finalized (finalizers run newest first) gets a Lua error
  instead of a call on a destroyed object. What a later binding from
  the host reads back is kept out of a script's reach, and host access to
  globals and tables is raw, so a metatable a script sets on `_G`, a table
  or a class metatable never runs inside a host call.
- **Globals:** scripts share the state's globals. Run them in an
  [`IsolatedRun`](#isolated-runs) if one run must not see or change what
  another left behind.
- **Errors:** messages and tracebacks show script source and names; decide
  what reaches the user.

## Isolated runs

Scripts that evaluate something on every cycle must not depend on what an
earlier run left behind: a global, a value written into a library table,
a finalizer still pending. A fresh `State` per run guarantees that, but
opening the libraries, binding the classes and compiling the script again
costs several times the run itself. `IsolatedRun` gives one run globals of
its own on a kept state. For a short evaluation script (`bench/isolation`;
Ryzen 7 5700U, GCC 15, Release):

| Per run | µs |
|---|---|
| fresh `State`: open libraries, bind, compile, run | 35.9 |
| `IsolatedRun` on a kept state, full GC included | 12.0 |
| plain call on a kept state, plus full GC | 7.9 |
| plain call on a kept state | 6.0 |

Run `bench/isolation` on your target for its numbers.


<!-- snippet-prelude
#include <functional>
#include <optional>
struct Station { double factor() const; };
extern Station station;
extern const char* script;
-->
```c++
#include <luaembed/IsolatedRun.hpp>

auto evaluate = lua.load(script, "=evaluate");   // compiled once, kept

{
    Lua::IsolatedRun run(lua);
    run.environment().setField("station", std::ref(station));
    std::optional<double> result = run.executeReturning<double>(*evaluate);
}   // previous _ENV back, environment dropped, full garbage collection
```

The environment lives as long as `run`. Several `execute` calls on one
`IsolatedRun` share it, so a script can define a function that the host
calls afterwards; nothing is reset between the calls.

What a run sees, built anew for every run:

- the state's global functions and other non-table values, copied;
- every global table (the libraries, the tables of bound classes) as a
  read-only stand-in: reading, calling, `pairs` and `#` go through,
  assigning raises, `rawset` writes only into this run's stand-in,
  `getmetatable` returns `false`. Stand-ins are shallow: a table inside one
  is the real table. To `next`, `rawget` and to C++ (LuaEmbed reads tables
  raw) a stand-in is empty: put a table meant for a bound function into
  `run.environment()` instead of a global;
- `_G` as the run's environment; `load` and `loadfile` default to it;
- not `package`, `debug`, `require` and `dofile`, which reach the real
  globals or run code outside the environment
  (`IsolationOptions::hiddenGlobals`).

The metatables of strings and `io` file handles are hidden from
`getmetatable` once a run was made, for good: each is one table for the
whole state, and through it the real `string` and file methods.

A closure made in a run keeps that run's environment, also after it: a
callback the host keeps cannot write into the state's globals, nor into a
later run's.

The destructor runs a full garbage collection outside any budget, so the
finalizers of this run run there, before the next run. The collector is
then running or stopped as before the run, whatever the script did.
Finalizers run without budget and interrupt (see
[Execution limits](#execution-limits));
`IsolationOptions::refuseFinalizers` (on by default) makes the run's
`setmetatable` refuse a metatable with `__gc`; turn it off for trusted
scripts that need finalizers. It covers that name only: do not hand the
original to scripts otherwise (in a table of yours, or through `debug`).

The collection walks the whole state, so it costs more the more Lua holds:
about 2 µs on a small state, over 400 µs with 2.5 MB of tables (same
machine). With `IsolationOptions::collectGarbage = false` the normal
collector cleans up instead. The globals of runs stay apart; memory use
swings higher, and C++ objects of a run are destroyed later. Finalizers, if
allowed, may then run during a later run.

A library function costs one more lookup in a run (`math` is a stand-in). In
a loop over many values, fetch it once:

```lua
local abs = math.abs
for i = 1, #a do sum = sum + abs(a[i] - b[i]) end
```

### Values from earlier runs

If a result should depend on earlier ones, keep them in C++ and hand them to
the run read-only. The host then decides what counts, and storing them with
the run makes it repeatable:

<!-- snippet-prelude
#include <luaembed/ArrayView.hpp>
#include <luaembed/IsolatedRun.hpp>
#include <optional>
#include <vector>
extern Lua::LuaRef evaluate;
-->
```c++
std::vector<double> recent;   // the last 20 results

Lua::ArrayView<const double> view(recent);   // must live as long as the run
Lua::IsolatedRun run(lua);
run.environment().setField("recent", view);  // #recent, recent[i]
std::optional<double> result = run.executeReturning<double>(evaluate);

if (result) {
    if (recent.size() == 20) recent.erase(recent.begin());
    recent.push_back(*result);
}
```

### Globals kept from run to run

To let the script itself decide what the next run gets, name the globals to
keep and the members that hold them, once:

<!-- snippet-prelude
#include <luaembed/StoringIsolatedRun.hpp>
#include <string>
#include <variant>
-->
```c++
struct Memory {
    int parts = 0;                             // start values
    std::variant<double, std::string> last;    // one of several types
    Lua::Value script;                         // any data, owned by the script
};

template <>
struct Lua::Describe<Memory> {
    static constexpr auto globals = std::make_tuple(
        Lua::global("parts", &Memory::parts),
        Lua::global("last", &Memory::last),
        Lua::global("static", &Memory::script));
};
```

<!-- snippet-prelude
#include <luaembed/StoringIsolatedRun.hpp>
#include <optional>
struct Memory { int parts = 0; };
template <>
struct Lua::Describe<Memory> {
    static constexpr auto globals = std::make_tuple(Lua::global("parts", &Memory::parts));
};
extern Lua::LuaRef evaluate;
-->
```c++
Memory memory;                                 // one per script

{
    Lua::StoringIsolatedRun run(lua, memory);  // sets parts, last, static
    std::optional<double> result = run.executeReturning<double>(evaluate);
    if (result) run.keep();                    // reads them back
}

if (memory.parts > 1000) memory = {};          // plain C++: read, store, reset
```

```lua
static = static or { values = {} }             -- nil on the first run
parts = parts + 1
static.values[#static.values + 1] = measure()
```

`keep()` is all or nothing. If a global holds something its member cannot,
the struct stays as it was, and the error is reported and returned:
`StoringIsolatedRun: 'parts': number expected, got string`. Without
`keep()` nothing is taken over.

| Member | What the global may hold |
|---|---|
| number, `bool`, `std::string`, enum, `std::shared_ptr<T>` | a value of this type |
| `std::optional<T>`, `std::variant<...>` | a `T` or nil, one of the types |
| `Lua::Value` | any plain data, nested tables included, as a copy |
| `Lua::LuaRef` | anything, as a reference |

A `Lua::Value` refuses functions, objects, coroutines and tables with a
metatable, and keeps at most 1000 table entries, 8 levels and 64 KiB of text.
`static constexpr Lua::KeepLimits limits{2000, 8};` in `Describe<Memory>`
changes that.

A `Lua::LuaRef` is not a copy: what the script changes inside a referenced
table stays changed, `keep()` or not. A kept function goes on using the
globals of its own run and keeps them in memory.

A number costs about 0.2 µs per run, a `Lua::Value` with a list of 20 numbers
about 7 µs (same machine).

A result now depends on the runs before it. To repeat an evaluation, store
the struct as it was before the run.

Not isolated: userdata and the C++ objects behind them (the host decides
what a run may change), values the host keeps from a run as `LuaRef`, and
the state's settings a script can change through a function it was given
(`collectgarbage("generational")`; exclude it with `excludedFunctions` if
that matters).
