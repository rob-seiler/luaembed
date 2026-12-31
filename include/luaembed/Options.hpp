#ifndef LUAEMBED_OPTIONS_HPP
#define LUAEMBED_OPTIONS_HPP

#include "Basics.hpp"
#include "Stack.hpp"
#include "detail/TypeTraits.hpp"

#include <optional>
#include <utility>

struct lua_State;

namespace Lua {

namespace detail {
/// Where the table of a Lua::Options parameter is on the stack.
struct OptionTable {
	lua_State* state;
	int index; ///< absolute stack index; 0 for no table
};
} // namespace detail

/**
 * @brief Reads an option table argument, `fn(a, b, { velocity = 10 })`,
 *        with defaults and uniform errors.
 *
 *     lua.binding.function("moveTo", [](double x, double y, Lua::Options opts) {
 *         const double velocity = opts.get("velocity", 1.0);          // default
 *         const auto mode = opts.get<std::string>("mode");             // required
 *         const auto id = opts.get<std::optional<int>>("id");          // may be missing
 *         ...
 *     });
 *
 * It takes the argument at its position: a table, or nil / missing for no
 * options (every option then takes its default); anything else raises
 * "bad argument #3 to 'moveTo' (table expected, got number)".
 *
 * A wrong or missing option raises a Lua error with the script's position:
 * "bad option 'velocity' to 'moveTo' (number expected, got string)". The
 * value is read as Stack<T> reads an argument: 2.5 is no int, a string no
 * number. A default is used only for a missing (nil) option, never for one
 * of the wrong type. Fields are read raw (no metamethods).
 *
 * The parameter is the only way to get one; a function written against the C
 * API reads it as RawStack::get<Lua::Options>(3).
 *
 * Options refers to the argument's stack slot: use it only during the call
 * that received it, like a std::string_view parameter. A borrowed string
 * (const char*, std::string_view) read from it stays valid as long.
 */
class Options {
public:
	/// Made by the binding for the call.
	explicit Options(detail::OptionTable table) noexcept : m_table(table) {}

	/// The required option @p name; std::optional<T> for one that may be missing.
	template <typename T>
	[[nodiscard]] T get(const char* name) const {
		using V = detail::remove_cvref_t<T>;
		if constexpr (detail::is_optional_v<V>) {
			if (!pushField(name)) {
				Basics::popStack(m_table.state, 1);
				return std::nullopt;
			}
			return V(read<typename V::value_type>(name));
		} else {
			pushField(name); // nil: read raises "... expected, got nil"
			return read<V>(name);
		}
	}

	/// The option @p name, or @p fallback if it is missing (nil).
	template <typename T>
	[[nodiscard]] T get(const char* name, T fallback) const {
		if (!pushField(name)) {
			Basics::popStack(m_table.state, 1);
			return fallback;
		}
		return read<T>(name);
	}

private:
	// Pushes field @p name, raw (nil without a table); false if it is nil.
	bool pushField(const char* name) const;

	// Reads the value on top as V and pops it; raises a bad option error if
	// it is not a V.
	template <typename V>
	V read(const char* name) const {
		std::optional<V> value = Stack<V>::tryGet(m_table.state, -1);
		if (!value) raiseBadOption(name, &describeReadFailure<V>);
		Basics::popStack(m_table.state, 1);
		return std::move(*value);
	}

	// Raises the error Stack<V>::get gives for the value on top; run
	// protected only to obtain its message ("number expected, got string").
	template <typename V>
	static int describeReadFailure(lua_State* state) {
		(void)Stack<V>::get(state, -1);
		return 0;
	}

	[[noreturn]] void raiseBadOption(const char* name, Basics::NativeFunction describer) const;

	detail::OptionTable m_table;
};

/// A Lua::Options parameter of a bound function; see Options.
template <>
struct Stack<Options> {
	/// Raises a Lua error unless the value is a table, nil or none.
	static Options get(lua_State* state, int index);
	// Host-side reads (a global, a result) use tryGet and pop the value: the
	// Options would refer to a slot that is gone.
	template <typename U = Options>
	static std::optional<U> tryGet(lua_State*, int) {
		static_assert(detail::dependent_false_v<U>,
		              "luaembed: Lua::Options can only be a parameter of a bound function; "
		              "read a table elsewhere as Lua::LuaRef");
		return std::nullopt;
	}
	template <typename U = Options>
	static void push(lua_State*, const U&) {
		static_assert(detail::dependent_false_v<U>, "luaembed: Options are read from Lua only");
	}
};

} // namespace Lua

#endif // LUAEMBED_OPTIONS_HPP
