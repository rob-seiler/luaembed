#ifndef LUAEMBED_ARGUMENTS_HPP
#define LUAEMBED_ARGUMENTS_HPP

#include "LuaRef.hpp"
#include "detail/ArgumentExtractor.hpp"
#include "detail/TypeTraits.hpp"

#include <cstddef>
#include <iterator>

struct lua_State;

namespace Lua {

namespace detail {
/// Where the arguments of a Lua::Arguments parameter are on the stack.
struct ArgumentRange {
	lua_State* state;
	int first; ///< stack index of the first one
	int count;
};
} // namespace detail

/**
 * @brief The remaining arguments of a call, any number of them: the last
 *        parameter of a bound function, method or static function.
 *
 *     lua.binding.function("sum", [](Lua::Arguments args) {
 *         double total = 0;
 *         for (int i = 1; i <= args.size(); ++i) total += args.get<double>(i);
 *         return total;
 *     });
 *
 * After other parameters it takes what is left:
 * `[](const std::string& format, Lua::Arguments rest)`. Arguments count from
 * 1, as in Lua, and from the first one this parameter takes.
 *
 * It refers to the arguments on Lua's stack: use it only during the call that
 * received it, like a std::string_view parameter.
 */
class Arguments {
public:
	class Iterator;

	/// Made by the binding for the call.
	explicit Arguments(detail::ArgumentRange range) noexcept : m_range(range) {}

	/// Number of arguments; a nil the script passes counts.
	[[nodiscard]] int size() const noexcept { return m_range.count; }

	/**
	 * @brief Argument @p i (1 .. size()), read as a parameter of type T is.
	 *
	 * One of another type raises the same error, with its position in the
	 * whole call: "bad argument #3 to 'sum' (number expected, got string)".
	 * Past the last one the argument is missing: an error too, or an empty
	 * std::optional. Throws std::out_of_range for @p i < 1.
	 */
	template <typename T>
	[[nodiscard]] decltype(auto) get(int i) const {
		return detail::ArgumentExtractor<T>::extract(m_range.state, slot(i));
	}

	/// Argument @p i as a reference to any value; nil past the last one.
	[[nodiscard]] LuaRef operator[](int i) const { return get<LuaRef>(i); }

	/// Iterates over the arguments as LuaRef.
	[[nodiscard]] Iterator begin() const noexcept;
	[[nodiscard]] Iterator end() const noexcept;

private:
	int slot(int i) const {
		if (i < 1 || i > m_range.count) checkMissing(i);
		return m_range.first + i - 1;
	}
	// Throws unless reading argument i finds an empty stack slot.
	void checkMissing(int i) const;

	detail::ArgumentRange m_range;
};

class Arguments::Iterator {
public:
	using iterator_category = std::input_iterator_tag;
	using value_type        = LuaRef;
	using difference_type   = std::ptrdiff_t;
	using pointer           = void;
	using reference         = LuaRef;

	Iterator(const Arguments& arguments, int i) noexcept : m_arguments(arguments), m_i(i) {}

	LuaRef operator*() const { return m_arguments[m_i]; }
	Iterator& operator++() noexcept {
		++m_i;
		return *this;
	}
	Iterator operator++(int) noexcept {
		Iterator old = *this;
		++m_i;
		return old;
	}
	bool operator==(const Iterator& other) const noexcept { return m_i == other.m_i; }
	bool operator!=(const Iterator& other) const noexcept { return m_i != other.m_i; }

private:
	Arguments m_arguments;
	int m_i;
};

inline Arguments::Iterator Arguments::begin() const noexcept { return {*this, 1}; }
inline Arguments::Iterator Arguments::end() const noexcept { return {*this, m_range.count + 1}; }

/// The arguments from @p index on; see Arguments.
template <>
struct Stack<Arguments> {
	static Arguments get(lua_State* state, int index) {
		const int count = Basics::getStackTop(state) - index + 1;
		return Arguments(detail::ArgumentRange{state, index, count > 0 ? count : 0});
	}
	template <typename U = Arguments>
	static void push(lua_State*, const U&) {
		static_assert(detail::dependent_false_v<U>, "luaembed: Arguments are read from Lua only");
	}
};

} // namespace Lua

#endif // LUAEMBED_ARGUMENTS_HPP
