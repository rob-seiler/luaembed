#ifndef LUAEMBED_DETAIL_STATEBINDING_HPP
#define LUAEMBED_DETAIL_STATEBINDING_HPP

#include "../Describe.hpp"

#include <initializer_list>
#include <type_traits>
#include <utility>

namespace Lua {

class State;

/**
 * @brief Class-binding facade, the @c binding member of a State: registers
 *        C++ classes, enums and functions.
 *
 *   state.binding.add<Vec, Mood>();                // by Lua::Describe<T>
 *   state.binding.type<Vec>("Vec").method<&Vec::length>("length");
 *   state.binding.function<&clamp>("Util", "clamp");
 *   state.binding.function("scale", [k](double x) { return x * k; });
 *
 * Holds a reference to its owning State and carries no state of its own.
 * Neither copyable nor movable. Defined in <luaembed/Bind.hpp>, which code
 * that registers types includes.
 */
class Binding {
public:
	explicit Binding(State& owner) : m_state(owner) {}

	Binding(const Binding&) = delete;
	Binding& operator=(const Binding&) = delete;
	Binding(Binding&&) = delete;
	Binding& operator=(Binding&&) = delete;

	/**
	 * @brief Register classes and enums by their Lua::Describe<T>.
	 *
	 * A class brings its base classes along; other types it uses (properties,
	 * parameters) are added explicitly, in any order. A type already added is
	 * skipped. If Describe<T>::members throws, the type counts as not added.
	 */
	template <typename... T>
	void add() {
		(addOne<T>(), ...);
	}

	/**
	 * @brief Register the class T under @p name and return its metatable, to
	 *        add members to: the direct way, without a Lua::Describe<T>.
	 *
	 * The class starts with the operators T has, toString() and the
	 * destructor. Calling it again for T is fine and keeps the members.
	 */
	template <typename T>
	Metatable<T> type(const char* name);

	/**
	 * @brief Bind an enum: creates the global table @p name with one integer
	 *        field per value, and (with EnumCheck::Values, the default) makes
	 *        E parameters/properties accept only these values. Without a
	 *        Lua::Describe<E>; otherwise use add.
	 *
	 * Enums travel as Lua integers. Reading a name that does not exist
	 * (`Color.Rde`) raises, as does adding one. Calling the table maps a value
	 * back to its name (`Color(4)` -> "Blue", nil if unknown). Use
	 * EnumCheck::None for bit flags, whose combinations are not listed.
	 *
	 * @code
	 * lua.binding.enumeration<Color>("Color", {{"Red", Color::Red}, {"Green", Color::Green}});
	 * // Lua: paint(Color.Red)
	 * @endcode
	 */
	template <typename E>
	void enumeration(const char* name, std::initializer_list<std::pair<const char*, E>> values,
	                 EnumCheck check = EnumCheck::Values);

	/// Bind a free function as the global @p name. Several functions are
	/// overloads (see Metatable::method).
	template <auto... Fns>
	void function(const char* name);

	/**
	 * @brief Bind a free function as `table.name`; the global table @p table
	 *        is created if missing.
	 *
	 * @throws std::runtime_error if the global @p table is not a table.
	 */
	template <auto... Fns>
	void function(const char* table, const char* name);

	/**
	 * @brief Bind a callable object as the global @p name: a lambda, with or
	 *        without captures, a std::function, a function object.
	 *
	 * @code
	 * lua.binding.function("scale", [factor](double x) { return x * factor; });
	 * @endcode
	 *
	 * Arguments and results are those of its call operator, as for a free
	 * function; a last parameter Lua::Arguments takes any number of further
	 * arguments. Lua owns the callable (copied or moved in) and destroys it
	 * once no script can call it any more, at the latest with the VM.
	 *
	 * @throws std::invalid_argument for an empty std::function or a null
	 *         function pointer.
	 */
	template <typename F, typename = std::enable_if_t<!std::is_convertible_v<F, const char*>>>
	void function(const char* name, F&& callable);

	/// Bind a callable object as `table.name`.
	template <typename F>
	void function(const char* table, const char* name, F&& callable);

private:
	template <typename T>
	void addOne();
	template <typename T, typename... B>
	void addBases(Metatable<T>& metatable, Bases<B...>);

	State& m_state;
};

} // namespace Lua

#endif // LUAEMBED_DETAIL_STATEBINDING_HPP
