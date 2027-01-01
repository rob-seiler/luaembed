#ifndef LUAEMBED_DETAIL_CALLER_HPP
#define LUAEMBED_DETAIL_CALLER_HPP

// Internal header: calling Lua functions and handling their errors.

#include "../Basics.hpp"
#include "../ErrorHandling.hpp"
#include "../LuaRef.hpp"
#include "../Stack.hpp"
#include "../StackGuard.hpp"
#include "CString.hpp"
#include "StateRegistry.hpp"
#include "TypeTraits.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

struct lua_State;

namespace Lua {
namespace detail {

/**
 * Calls Lua functions on one thread of a VM, protected and under the VM's
 * limits, and turns failures into LuaErrors: reported to the VM's logger and
 * handler (State's executeFunction*), or returned to the caller (callbacks,
 * IsolatedRun). A view: the StateContext has to outlive it. Defined in
 * src/Caller.cpp.
 */
class Caller {
public:
	using NativeFunction = Basics::NativeFunction;

	Caller(StateContext* context, lua_State* state) noexcept : m_state(state), m_context(context) {}

	// Pops the error message from the top of the Lua stack (if any) and
	// returns it packaged as a LuaError. Made explicit so the stack effect
	// is visible at the call site: pair it with reportError(LuaError) for
	// the Lua-status path.
	LuaError popErrorFromStack(LuaError::Category category, LuaError::Status status);

	// Fans a LuaError out to the configured logger and handler. The logger
	// runs first so a throwing handler does not erase the log. No Lua-stack
	// side effects — use popErrorFromStack() to construct an error from the
	// stack, or construct a LuaError directly for synthetic failures.
	void reportError(LuaError err);

	// Choke-point for the "Lua API returned a status code" pattern. On Ok
	// this is a no-op that returns Ok; on any error status it pops the error
	// from the stack and dispatches to logger/handler. Both overloads exist
	// so callers that already hold a Status don't round-trip through int.
	LuaError::Status reportStatus(LuaError::Category category, int rawStatus);
	LuaError::Status reportStatus(LuaError::Category category, LuaError::Status status);

	// loadScript's result: a Load error from the stack, or InvalidKey
	// (nothing on the stack) reported with its own message.
	LuaError::Status reportLoadStatus(LuaError::Status status);

	// reportStatus for the status of callFunction, with the Ok path inline:
	// a host call that succeeds does not leave the header.
	LuaError::Status finishCall(int rawStatus) {
		const auto status = static_cast<LuaError::Status>(rawStatus);
		if (status == LuaError::Status::Ok) return status;
		return reportStatus(LuaError::Category::Runtime, status);
	}

	// Shared tail for the *Returning overloads: read the top stack value via
	// Stack<T>::tryGet (which handles both class-pointer userdata and value
	// types correctly), then always pop the one return slot the caller's
	// pcall(..., 1) reserved. The earlier `getTypeFor<T>() == getType(-1)`
	// gate was broken for class pointers — every T* mapped to LightUserData
	// while bound objects live as full userdata, so the optional was always
	// nullopt for bound returns.
	//
	// Tuple/pair T: the call reserved one slot per element; each is read with
	// its own Stack<E>::tryGet and all slots are popped regardless of outcome.
	//
	// A result of the wrong type is reported as ResultTypeMismatch through
	// the handler, after the results are popped (@p api and the function:
	// @p name, or a reference when null), and yields nullopt.
	template <typename T>
	std::optional<T> popTypedReturn(const char* api, const CString* name) {
		static_assert(!is_borrowed_string_v<T>,
		              "luaembed: std::string_view / const char* cannot be a return "
		              "type here — the Lua string is popped before you can read it. "
		              "Use std::string.");
		if constexpr (is_tuple_like_v<T>) {
			constexpr int count = resultCount<T>();
			std::optional<LuaError> error;
			std::optional<T> result = readTupleFromTop<T>(
				api, name, error, std::make_index_sequence<static_cast<std::size_t>(count)>{});
			Basics::popStack(m_state, count); // before the report: a throwing handler leaves the stack clean
			if (error) reportError(std::move(*error));
			return result;
		} else {
			std::optional<T> result = Stack<T>::tryGet(m_state, -1);
			if (result) {
				Basics::popStack(m_state, 1);
				return result;
			}
			reportResultMismatch(api, name, &describeReadFailure<T>);
			return std::nullopt;
		}
	}

	/// Why the value at @p slot is not of the type @p describer reads (the
	/// message Stack<T>::get raises, "number expected, got nil"). Stack unchanged.
	std::string readFailureReason(int slot, NativeFunction describer);
	/**
	 * @brief First half of the executeFunction* calls: reserve Lua stack room
	 *        for @p numArgs arguments and @p numResults results, then push the
	 *        function @p name.
	 *
	 * Reports FunctionNotFound or StackOverflow itself (with @p api in the
	 * message) and leaves the stack unchanged on failure. On Ok the function
	 * is on top.
	 */
	LuaError::Status prepareCall(const char* api, const CString& name,
	                             std::size_t numArgs, int numResults);
	/// prepareCall for a referenced function; throws std::logic_error (stack
	/// unchanged) if @p fn belongs to another VM or its VM is gone.
	LuaError::Status prepareCall(const char* api, const LuaRef& fn,
	                             std::size_t numArgs, int numResults);
	/// Reserves stack room for a call; false if the stack cannot grow so far.
	bool hasCallStackRoom(std::size_t numArgs, int numResults);

	/// Second half of executeFunction: push the arguments above the function
	/// prepareCall left on top, then call it.
	template <int NumRet, typename... Args>
	LuaError::Status pushArgumentsAndCall(const Args&... args) {
		if constexpr ((is_nothrow_push_v<std::decay_t<const Args>> && ...)) {
			(Stack<std::decay_t<const Args>>::push(m_state, args), ...);
		} else {
			// A throwing push (e.g. a non-owning shared_ptr) must not leave the
			// function and the earlier arguments behind.
			StackGuard pushGuard(m_state);
			(Stack<std::decay_t<const Args>>::push(m_state, args), ...);
			pushGuard.release();
		}
		return finishCall(callFunction(sizeof...(args), NumRet));
	}

	/**
	 * @brief calls a function that is on the stack
	 * @param numArgs The number of arguments that are on the stack
	 * @param numResults The number of results that are expected
	 * @return The status of the lua virtual machine
	*/
	int callFunction(int numArgs, int numResults);

private:
	template <typename T, std::size_t... I>
	std::optional<T> readTupleFromTop(const char* api, const CString* name,
	                                  std::optional<LuaError>& error, std::index_sequence<I...>) {
		constexpr int count = static_cast<int>(sizeof...(I));
		// Element I sits at stack index -(count - I).
		std::tuple<std::optional<std::tuple_element_t<I, T>>...> parts{
			Stack<std::tuple_element_t<I, T>>::tryGet(m_state, static_cast<int>(I) - count)...};
		if (!(std::get<I>(parts).has_value() && ...)) {
			const bool ok[] = {std::get<I>(parts).has_value()...};
			constexpr NativeFunction describers[] = {&describeReadFailure<std::tuple_element_t<I, T>>...};
			int first = 0;
			while (ok[first]) ++first;
			error = resultTypeMismatch(api, name, first + 1, count - first, describers[first]);
			return std::nullopt;
		}
		return T(std::move(*std::get<I>(parts))...);
	}

	// Raises the Lua error Stack<T>::get gives for the value on top; run
	// protected by resultTypeMismatch only to obtain its message.
	template <typename T>
	static int describeReadFailure(lua_State* state) {
		(void)Stack<T>::get(state, -1);
		return 0;
	}

	/// The ResultTypeMismatch error for result @p position (1-based), found
	/// @p depth slots below the top, with the message @p describer raises.
	/// Stack unchanged.
	LuaError resultTypeMismatch(const char* api, const CString* name, int position,
	                            int depth, NativeFunction describer);
	/// The single-result failure path, out of line to keep the read inline:
	/// pops the result, then reports its resultTypeMismatch.
	void reportResultMismatch(const char* api, const CString* name, NativeFunction describer);

	/**
	 * @brief loads a function from the global scope onto the stack
	 * @param funcName The name of the function
	 * @return true if the function was found and loaded, false otherwise
	*/
	bool loadFunction(const CString& funcName);

	/// Reports that hasCallStackRoom failed, with @p callee in the message.
	LuaError::Status reportCallStackOverflow(const char* api, std::string_view callee,
	                                         std::size_t numArgs, int numResults);

	lua_State* m_state;
	StateContext* m_context;
};

} // namespace detail
} // namespace Lua

#endif // LUAEMBED_DETAIL_CALLER_HPP
