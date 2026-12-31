#ifndef LUAEMBED_RAWSTACK_HPP
#define LUAEMBED_RAWSTACK_HPP

#include "Basics.hpp"
#include "Debug.hpp"
#include "LuaRef.hpp"
#include "Stack.hpp"
#include "Type.hpp"
#include "Value.hpp"
#include "detail/Config.hpp"
#include "detail/CreateObject.hpp"

#include <string>
#include <utility>
#include <vector>

struct lua_State;

namespace Lua {

class State;

/**
 * @brief Typed access to Lua's stack, for code next to the Lua C API.
 *
 *     int half(lua_State* L) {
 *         Lua::RawStack stack(L);
 *         return stack.push(stack.get<double>(1) / 2);
 *     }
 *
 *     lua.registerNativeFunction<&half>("half");
 *
 * Everything else is reached without the stack: State::variables, LuaRef,
 * State::binding (Lua::Arguments for any number of arguments) and
 * State::executeFunctionReturning.
 *
 * A view: it refers to the lua_State, neither owns it nor restores the stack
 * (see StackGuard). Indices are Lua's: 1 is the first value, the first
 * argument in a C function; -1 the one on top. As in the C API, a push does
 * not check for room: Lua guarantees a C function 20 values (LUA_MINSTACK)
 * beyond its arguments, luaL_checkstack makes room for more.
 */
class RawStack {
public:
	explicit RawStack(lua_State* state) noexcept : m_state(state) {}
	/// The stack of @p state, which has to outlive this view.
	explicit RawStack(const State& state) noexcept;

	/// Number of values on the stack; in a C function its arguments at first.
	[[nodiscard]] int size() const { return Basics::getStackTop(m_state); }

	/// Type of the value at @p index; Type::None if there is none.
	[[nodiscard]] Type type(int index = -1) const { return Basics::getType(m_state, index); }

	/**
	 * @brief The value at @p index; the stack is unchanged.
	 *
	 * A value of another type raises a Lua error, as for a parameter of a
	 * bound function. Use it where a script called: on the host side no
	 * protected call would catch that error.
	 */
	template <typename T>
	[[nodiscard]] T get(int index) const { return Stack<T>::get(m_state, index); }

	/// Upvalue @p index (from 1) of the running C function; read as get().
	template <typename T>
	[[nodiscard]] T upvalue(int index) const { return get<T>(Basics::calcUpValueIndex(index)); }

	/// Reference to the value at @p index; the stack is unchanged.
	[[nodiscard]] LuaRef ref(int index) const { return LuaRef::fromStack(m_state, index); }

	/// All values, the bottom one first; the stack is unchanged.
	[[nodiscard]] std::vector<Value> values() const { return Debug::readStack(m_state); }

	/// Push @p values, the last one ends up on top. Returns their number,
	/// what a C function returns for them as its results.
	template <typename... Args>
	int push(Args... values) {
		(Stack<Args>::push(m_state, values), ...);
		return static_cast<int>(sizeof...(Args));
	}

	/// Remove the @p count values on top.
	void pop(int count = 1) { Basics::popStack(m_state, count); }

	/// Push the global @p name (nil if not set); returns its type. Raw: a
	/// metatable on the globals table is not consulted.
	Type pushGlobal(const char* name) { return Basics::pushGlobal(m_state, name); }

	/// Pop the value on top into the global @p name. Raw, as pushGlobal.
	void setGlobal(const char* name) { Basics::setGlobal(m_state, name); }

	/**
	 * @brief Construct a T in a new userdata on top of the stack.
	 *
	 * The userdata has no metatable: Lua frees its memory, but the destructor
	 * runs only if a metatable with __gc is assigned (assignMetaTable). For a
	 * bound class use createObject.
	 */
	template <class T, typename... Args>
	T* createUserData(Args&&... args) {
		return detail::constructUserData<T>(m_state, std::forward<Args>(args)...);
	}

	/**
	 * @brief Construct an object of a bound class in a new userdata on top of
	 *        the stack, with the class's metatable; Lua owns it.
	 *
	 * Throws std::logic_error if the class is not registered (Binding::add,
	 * Binding::type).
	 */
	template <class T, typename... Args>
	T* createObject(Args&&... args) {
		return detail::createObject<T>(m_state, std::forward<Args>(args)...);
	}

	/// Set the metatable @p name (State::createMetaTable) on the table or
	/// userdata on top; false, nothing changed, if there is none.
	bool assignMetaTable(const char* name);

	/**
	 * @brief Push a string by reference, without copying its bytes.
	 *
	 * The caller MUST guarantee that the buffer behind @p s outlives every Lua
	 * reference to it: either until lua_close, or until State::transferOwnership
	 * has handed the holding container to Lua's GC.
	 *
	 * @note Lua 5.5 only (lua_pushexternalstring; LUAEMBED_HAS_EXTERNAL_STRINGS).
	 * @note Mutating @p s while Lua holds a reference is undefined behavior;
	 *       Lua relies on string immutability for hash caching and interning.
	 */
#if LUAEMBED_HAS_EXTERNAL_STRINGS
	void pushExternalString(const std::string& s);
	void pushExternalString(std::string&&) = delete;
#endif

private:
	lua_State* m_state;
};

} // namespace Lua

#endif // LUAEMBED_RAWSTACK_HPP
