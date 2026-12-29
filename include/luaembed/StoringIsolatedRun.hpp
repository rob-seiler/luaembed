#ifndef LUAEMBED_STORINGISOLATEDRUN_HPP
#define LUAEMBED_STORINGISOLATEDRUN_HPP

#include "Describe.hpp"
#include "IsolatedRun.hpp"
#include "Value.hpp"
#include "detail/TypeTraits.hpp"

#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

namespace Lua {

namespace detail {

template <typename T, typename = void>
struct has_globals : std::false_type {};
template <typename T>
struct has_globals<T, std::void_t<decltype(Describe<T>::globals)>> : std::true_type {};

template <typename T, typename = void>
struct keep_limits { static constexpr KeepLimits value{}; };
template <typename T>
struct keep_limits<T, std::void_t<decltype(Describe<T>::limits)>> {
	static constexpr KeepLimits value = Describe<T>::limits;
};

/// Types that own what they hold, or refer to it safely (LuaRef).
template <typename F>
struct is_keepable
	: std::bool_constant<!std::is_pointer_v<F> && !is_bound_class_v<F> && !is_array_view_v<F> &&
	                     !is_std_function_v<F> && !is_tuple_like_v<F> && !is_borrowed_string_v<F> &&
	                     (!is_smart_ptr_v<F> || is_shared_ptr_v<F>)> {};
// Value only as the member itself: it holds nil and every plain type already.
template <>
struct is_keepable<Value> : std::true_type {};
template <typename F>
struct is_keepable<std::optional<F>>
	: std::bool_constant<is_keepable<F>::value && !std::is_same_v<F, Value>> {};
template <typename... F>
struct is_keepable<std::variant<F...>>
	: std::bool_constant<((std::is_same_v<F, std::monostate> ||
	                       (is_keepable<F>::value && !std::is_same_v<F, Value>)) && ...)> {};

/// Why the value at @p index is not plain data within @p limits ("cannot
/// keep a function"); empty if it is. Stack unchanged.
std::string plainDataProblem(lua_State* state, int index, const KeepLimits& limits);

} // namespace detail

/**
 * @brief An IsolatedRun that hands chosen globals from run to run, through a
 *        C++ struct.
 *
 * Describe<T>::globals names the globals and the members holding them. The
 * constructor sets them from @p memory, keep() reads them back:
 *
 * @code
 * struct Memory {
 *     int parts = 0;
 *     Lua::Value script;       // any plain data
 * };
 *
 * template <>
 * struct Lua::Describe<Memory> {
 *     static constexpr auto globals = std::make_tuple(
 *         Lua::global("parts", &Memory::parts),
 *         Lua::global("static", &Memory::script));
 * };
 *
 * Memory memory;                              // one per script
 * {
 *     Lua::StoringIsolatedRun run(lua, memory);
 *     if (run.execute(chunk) == Lua::LuaError::Status::Ok) run.keep();
 * }
 * @endcode
 *
 * The type of a member decides what its global may hold when it is kept:
 * - numbers, bool, std::string, enums, std::optional, std::variant, a
 *   shared_ptr to a bound class: a value of that type;
 * - Value: a copy of plain data, nested tables included, within KeepLimits.
 *   Functions, userdata, coroutines and tables with a metatable are refused;
 * - LuaRef: anything, as a reference. What a script changes inside a
 *   referenced table stays changed without keep(), and a function keeps the
 *   globals of its own run alive. It must not outlive the State.
 */
template <typename T>
class StoringIsolatedRun : public IsolatedRun {
	static_assert(detail::has_globals<T>::value,
	              "luaembed: StoringIsolatedRun<T> needs Lua::Describe<T>::globals, a std::tuple of "
	              "Lua::global(\"name\", &T::member)");

public:
	/// @p memory must outlive the run.
	StoringIsolatedRun(State& state, T& memory, const IsolationOptions& options = {})
	: IsolatedRun(state, options), m_memory(memory) {
		std::apply([this](const auto&... kept) { (this->set(kept), ...); }, Describe<T>::globals);
	}

	/**
	 * @brief Copy the globals back into the struct.
	 *
	 * All or nothing: if one of them holds something its member cannot, the
	 * struct stays as it was, the error is reported (ResultTypeMismatch,
	 * "StoringIsolatedRun: 'parts': number expected, got string") and its
	 * status returned. Without this call the struct is not changed.
	 */
	LuaError::Status keep() {
		return std::apply([this](const auto&... kept) { return this->keepAll(kept...); }, Describe<T>::globals);
	}

private:
	static constexpr KeepLimits kLimits = detail::keep_limits<T>::value;
	static_assert(kLimits.entries >= 0 && kLimits.depth >= 0 && kLimits.depth <= 100,
	              "luaembed: KeepLimits: entries must not be negative, depth is 0 to 100");

	template <typename Owner, typename F>
	void set(const Global<Owner, F>& kept) {
		static_assert(detail::is_keepable<F>::value,
		              "luaembed: a kept global needs a member that owns its value (number, bool, "
		              "std::string, enum, std::optional, std::variant, std::shared_ptr), Lua::Value "
		              "for any data, or Lua::LuaRef for a reference");
		environment().setField(kept.name, m_memory.*kept.member);
	}

	template <typename... Owner, typename... F>
	LuaError::Status keepAll(const Global<Owner, F>&... kept) {
		std::optional<LuaError> error;
		std::tuple<std::optional<F>...> values;
		std::apply([&](auto&... value) { (void)(read(kept, value, error) && ...); }, values);
		if (error) return refuse(std::move(*error));
		std::apply([&](auto&... value) { ((m_memory.*kept.member = std::move(*value)), ...); }, values);
		return LuaError::Status::Ok;
	}

	template <typename Owner, typename F>
	bool read(const Global<Owner, F>& kept, std::optional<F>& out, std::optional<LuaError>& error) {
		lua_State* state = pushGlobal(kept.name);
		const StackGuard guard(state); // pops the value
		if constexpr (std::is_same_v<F, Value>) {
			const std::string problem = detail::plainDataProblem(state, -1, kLimits);
			if (problem.empty()) {
				out = Value::fromStack(-1, state);
			} else {
				error = refusal(kept.name, problem);
			}
		} else {
			out = Stack<F>::tryGet(state, -1);
			if (!out) error = refusal(kept.name, &raiseReadFailure<F>);
		}
		return out.has_value();
	}

	// The error Stack<F>::get gives; run protected, for its message only.
	template <typename F>
	static int raiseReadFailure(lua_State* state) {
		(void)Stack<F>::get(state, -1);
		return 0;
	}

	T& m_memory;
};

} // namespace Lua

#endif // LUAEMBED_STORINGISOLATEDRUN_HPP
