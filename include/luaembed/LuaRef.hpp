#ifndef LUAEMBED_LUAREF_HPP
#define LUAEMBED_LUAREF_HPP

#include "Basics.hpp"
#include "FieldProxy.hpp"
#include "Stack.hpp"
#include "StackGuard.hpp"
#include "Table.hpp"
#include "Type.hpp"
#include "TypeMismatchException.hpp"
#include "detail/TypeTraits.hpp"

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>

struct lua_State;

namespace Lua {

namespace detail {
class CallbackCall; // Function.hpp
template <typename Step> class TableRange; // the end of this header
template <typename Key, typename Value> struct FieldStep;
template <typename T> struct ElementStep;
}

/**
 * @brief Strong reference to a Lua value (any type), held from C++.
 *
 * The value stays alive as long as the LuaRef (or a copy) exists. Made by
 * RawStack::ref, Variables::ref, State::load, field() or as a parameter of a
 * bound function (Stack<LuaRef>); pushed back wherever a value is pushed
 * (executeFunction arguments, Table::setElement, return values).
 *
 * - Copying makes a new reference to the same value; moving takes it over.
 * - A ref belongs to one VM. Using it with a State or lua_State of another VM
 *   throws std::logic_error; coroutines of the same VM are fine.
 * - A ref may outlive its VM: every access then throws std::logic_error,
 *   destroying or resetting it does nothing.
 * - A ref to a global holds the value the global had when the ref was made;
 *   reassigning the global later does not change the ref.
 * - Every access is raw (no metamethods), as with Table; only toString
 *   calls __tostring.
 * - Not thread-safe; the same rules as for State apply.
 *
 * A default-constructed LuaRef is empty: it reads as nil and belongs to no VM.
 */
class LuaRef {
public:
	LuaRef() noexcept = default;
	LuaRef(const LuaRef& other);
	LuaRef(LuaRef&& other) noexcept;
	LuaRef& operator=(const LuaRef& other);
	LuaRef& operator=(LuaRef&& other) noexcept;
	~LuaRef();

	/// Reference the value at @p index of @p state (stack unchanged). The VM
	/// must be wrapped by a Lua::State (std::logic_error otherwise).
	static LuaRef fromStack(lua_State* state, int index);

	/// Release the reference; the LuaRef is empty afterwards.
	void reset() noexcept;

	[[nodiscard]] Type type() const;
	[[nodiscard]] bool isNil() const { return type() == Type::Nil; }

	/// Read the value as T; throws TypeMismatchException if it is not a T
	/// (same conversion rules as Stack<T>::tryGet).
	template <typename T>
	[[nodiscard]] T get() const {
		assertOwnedRead<T>();
		if (m_main == nullptr) throw TypeMismatchException(Basics::getTypeFor<T>(), Type::Nil, "LuaRef");
		lua_State* state = pushValue();
		const StackGuard guard(state); // pops the value, also if the read throws
		std::optional<T> value = Stack<T>::tryGet(state, -1);
		const Type actual = Basics::getType(state, -1);
		if (!value) throw TypeMismatchException(Basics::getTypeFor<T>(), actual, "LuaRef");
		return std::move(*value);
	}

	/// Read the value as T; nullopt if it is not a T.
	template <typename T>
	[[nodiscard]] std::optional<T> tryGet() const {
		assertOwnedRead<T>();
		if (m_main == nullptr) return std::nullopt; // empty: no VM to read nil with
		lua_State* state = pushValue();
		const StackGuard guard(state); // pops the value, also if the read throws
		return Stack<T>::tryGet(state, -1);
	}

	/**
	 * @brief The value as text, for any type: as Lua's tostring, whether or
	 *        not the script has the base library. An empty LuaRef is "nil".
	 *
	 * __tostring is called if the value has one, protected and under the
	 * State's limits. Throws LuaException if it fails or returns no string
	 * (in a bound function it becomes the same Lua error again).
	 */
	[[nodiscard]] std::string toString() const;

	/// Field @p key of the referenced table, raw. `field<T>(key)` reads it as
	/// T (std::optional, nullopt if missing or not a T); `field(key)` returns
	/// a LuaRef to it (nil if missing). Throws TypeMismatchException if the
	/// referenced value is not a table.
	template <typename T = void, typename Key>
	[[nodiscard]] auto field(Key key) const {
		lua_State* state = pushField(std::move(key));
		StackGuard guard(state); // pops the field on every exit
		if constexpr (std::is_void_v<T>) {
			return refTop();
		} else {
			assertOwnedRead<T>();
			return Stack<T>::tryGet(state, -1);
		}
	}

	/// Set field @p key of the referenced table (raw, the same key checks as
	/// Table::setElement). Throws TypeMismatchException if the value is not a table.
	template <typename Key, typename Value>
	void setField(Key key, Value value) const {
		lua_State* state = pushTable();
		StackGuard guard(state);
		Table(state, -1).setElement(std::move(key), std::move(value));
	}

	/**
	 * @brief setField that returns the ref, to build a table in one
	 *        expression:
	 *
	 *     Lua::LuaRef result = lua.newTable()
	 *         .set("ok", true)
	 *         .set("reason", std::optional<std::string>{})   // empty: no field
	 *         .set("measurements", lua.newTable().set("Fmax", 12.5));
	 *
	 * An empty std::optional writes nil, so the field is left out. A LuaRef
	 * value stores the referenced value itself: the same table under two keys
	 * is one table.
	 */
	template <typename Key, typename Value>
	LuaRef& set(Key key, Value value) & {
		setField(std::move(key), std::move(value));
		return *this;
	}
	template <typename Key, typename Value>
	LuaRef&& set(Key key, Value value) && {
		setField(std::move(key), std::move(value));
		return std::move(*this);
	}

	/**
	 * @brief The fields of the referenced table, for a range-based for, as
	 *        pairs in Lua: in no particular order, raw (no __pairs).
	 *
	 *     for (auto [key, value] : cfg.fields()) ...                      // LuaRefs
	 *     for (auto [name, limit] : cfg.fields<std::string, double>()) ...
	 *
	 * With types, each field is read as get<T>() reads a value and a field of
	 * another type throws TypeMismatchException. Cheaper than LuaRefs, which
	 * take a registry reference each.
	 *
	 * The loop body may change and clear existing fields, not add new ones
	 * (fields may then be skipped or repeated, or std::logic_error is thrown).
	 * Throws TypeMismatchException if the value is not a table.
	 */
	template <typename Key = LuaRef, typename Value = LuaRef>
	[[nodiscard]] detail::TableRange<detail::FieldStep<Key, Value>> fields() const;

	/**
	 * @brief The values at 1, 2, 3, ... of the referenced table up to the
	 *        first nil, in this order, as ipairs in Lua, but raw.
	 *
	 *     for (double point : list.elements<double>()) ...
	 *
	 * LuaRefs without a type; otherwise as fields(). The loop body may change
	 * the table as it likes.
	 */
	template <typename T = LuaRef>
	[[nodiscard]] detail::TableRange<detail::ElementStep<T>> elements() const;

	/// Give the referenced table the metatable registered under @p name
	/// (luaL_newmetatable, a bound class); false, and nothing changed, if
	/// there is none. Throws TypeMismatchException if the value is not a
	/// table: a bound userdata keeps the metatable its type checks rely on.
	bool setMetatable(const char* name) const;

	/**
	 * @brief Run the referenced main chunk (State::load) with @p env as its
	 *        globals (_ENV) from now on; nil for none.
	 *
	 * Sets the chunk's _ENV upvalue. This does not keep runs apart:
	 * functions the chunk defined in earlier runs share that upvalue and see
	 * @p env too, and tables put into @p env (libraries) are the real ones.
	 * Use IsolatedRun to run a chunk repeatedly with runs kept apart. Throws
	 * std::logic_error if the value is not a Lua function whose first upvalue
	 * is _ENV (a C function, a function not using globals, a function other
	 * than a main chunk stripped of names) or @p env belongs to another VM.
	 */
	void setEnvironment(const LuaRef& env) const;

	/// Raw equality of the referenced values; refs of different VMs are unequal.
	friend bool operator==(const LuaRef& a, const LuaRef& b);
	friend bool operator!=(const LuaRef& a, const LuaRef& b) { return !(a == b); }

	/// Push the value onto @p state (nil for an empty ref). Throws
	/// std::logic_error if the VM is gone or @p state belongs to another VM.
	void push(lua_State* state) const;

	/// Whether @p state belongs to this ref's VM (false for an empty ref).
	[[nodiscard]] bool belongsTo(lua_State* state) const noexcept;

	/**
	 * @brief A path into the referenced table: `cfg["window"]["width"].get<int>()`.
	 *        Resolved only by get / tryGet / set / ref; see FieldProxy.
	 *
	 * Started from a temporary LuaRef, the proxy takes the ref over.
	 */
	template <typename Key>
	[[nodiscard]] FieldProxy<detail::RefRoot, Key> operator[](Key key) const&;
	template <typename Key>
	[[nodiscard]] FieldProxy<detail::OwnedRefRoot, Key> operator[](Key key) &&;

private:
	friend class detail::CallbackCall;
	friend struct detail::LuaRefAccess;

	// The VM's main thread; throws std::logic_error for an empty ref or a
	// VM that is gone.
	lua_State* mainThread() const;

	template <typename T>
	static constexpr void assertOwnedRead() {
		static_assert(!detail::is_borrowed_string_v<T>,
		              "luaembed: read strings from a LuaRef as std::string; the value is "
		              "popped before the read returns.");
	}

	// Pushes the value onto m_main and returns m_main (not for an empty ref).
	lua_State* pushValue() const;
	// Pushes the referenced table onto m_main; throws TypeMismatchException
	// (stack unchanged) if the value is not a table.
	lua_State* pushTable() const;
	// Throws TypeMismatchException if the value is not a table.
	void checkTable() const;

	template <typename Key>
	lua_State* pushField(Key key) const {
		if constexpr (std::is_same_v<Key, const char*> || std::is_same_v<Key, char*>) {
			return pushStringField(key);
		} else {
			lua_State* state = pushTable();
			StackGuard guard(state); // drops the table if the key push throws
			Stack<Key>::push(state, std::move(key));
			rawGetAndRemoveTable(state);
			guard.release();
			return state;
		}
	}
	// pushField for a string key, in one lookup where possible.
	lua_State* pushStringField(const char* key) const;
	// table, key on top -> value on top (table removed).
	static void rawGetAndRemoveTable(lua_State* state);
	// A ref to the value on top of m_main (stack unchanged), of this ref's VM:
	// fromStack without looking the VM up again.
	LuaRef refTop() const;

	void release() noexcept;

	lua_State*          m_main = nullptr;     // main thread; nullptr = empty
	const void*         m_registry = nullptr; // VM identity: the registry table
	int                 m_ref = -1;           // LUA_REFNIL: nil (see LuaRef.cpp)
	std::weak_ptr<void> m_alive;              // the VM context's liveness token
};

/// A LuaRef parameter of a bound function takes any value (nil included).
template <>
struct Stack<LuaRef> {
	static void push(lua_State* state, const LuaRef& value) { value.push(state); }
	static LuaRef get(lua_State* state, int index) { return LuaRef::fromStack(state, index); }
	static std::optional<LuaRef> tryGet(lua_State* state, int index) {
		return LuaRef::fromStack(state, index);
	}
};

// FieldProxy members that need the complete LuaRef.

namespace detail {
struct OwnedRefRoot {
	LuaRef ref;
	lua_State* state() const { return LuaRefAccess::stateOf(ref); }
	void push(lua_State* state) const { ref.push(state); }
	bool pushField(lua_State* state, const char* key, Type& type) const {
		return refFieldStep(state, ref, key, type);
	}
	static constexpr const char* name() noexcept { return "(ref)"; }
};
} // namespace detail

template <typename Root, typename... Keys>
LuaRef FieldProxy<Root, Keys...>::ref() && {
	lua_State* state = m_root.state();
	if (state == nullptr) throw TypeMismatchException(Type::Table, Type::Nil, describe(0).c_str());
	const StackGuard guard(state, 0);
	std::size_t broken = 0;
	const Type type = walk<sizeof...(Keys)>(state, broken);
	if (broken != kWhole) throw TypeMismatchException(Type::Table, type, describe(broken).c_str());
	return LuaRef::fromStack(state, -1);
}

template <typename Key>
FieldProxy<detail::RefRoot, Key> LuaRef::operator[](Key key) const& {
	return FieldProxy<detail::RefRoot, Key>(detail::RefRoot{this}, std::tuple<Key>(std::move(key)));
}

template <typename Key>
FieldProxy<detail::OwnedRefRoot, Key> LuaRef::operator[](Key key) && {
	return FieldProxy<detail::OwnedRefRoot, Key>(detail::OwnedRefRoot{std::move(*this)},
	                                             std::tuple<Key>(std::move(key)));
}

// The ranges LuaRef::fields and LuaRef::elements return.

namespace detail {

/**
 * A position in a table. Between two steps nothing stays on the Lua stack:
 * the loop body may call Lua, and leaving the loop needs no cleanup. Works on
 * the VM's main thread, as LuaRef does. Defined in src/TableIteration.cpp.
 */
class TableCursor {
public:
	TableCursor() = default;
	explicit TableCursor(LuaRef table) : m_table(std::move(table)) {}

	/// Goes to the next field and pushes its key and value; null, nothing
	/// pushed, after the last one. Throws std::logic_error if the table was
	/// changed so that Lua cannot go on.
	lua_State* nextField();

	/// Pushes element 1, 2, ...; null, nothing pushed, at the first nil.
	lua_State* nextElement();

	/// "field 'width'", the field whose key is at @p keyIndex, for errors.
	static std::string fieldName(lua_State* state, int keyIndex);
	/// "element 3", the current one.
	[[nodiscard]] std::string elementName() const;

private:
	LuaRef m_table;
	LuaRef m_key; // the current field's; its registry slot is reused
	std::int64_t m_index = 0;
};

template <typename T>
constexpr void assertOwnedIteration() {
	static_assert(!is_borrowed_string_v<T>,
	              "luaembed: iterate strings as std::string; the value is popped before "
	              "the loop body runs.");
}

/// The loop's side: an input iterator whose Step reads the next value.
/// Dereferencing hands the value over: dereference once per step, as a
/// range-based for does.
template <typename Step>
class TableIterator {
public:
	using iterator_category = std::input_iterator_tag;
	using value_type        = typename Step::value_type;
	using difference_type   = std::ptrdiff_t;
	using pointer           = value_type*;
	using reference         = value_type&&;

	TableIterator() = default; // the end
	explicit TableIterator(LuaRef table) : m_cursor(std::move(table)) { ++*this; }

	reference operator*() const { return std::move(*m_current); }

	TableIterator& operator++() {
		m_current.reset(); // the end, should the read throw
		Step::read(m_cursor, m_current);
		return *this;
	}
	void operator++(int) { ++*this; }

	/// Only a comparison with end() is meaningful.
	bool operator==(const TableIterator& other) const noexcept {
		return m_current.has_value() == other.m_current.has_value();
	}
	bool operator!=(const TableIterator& other) const noexcept { return !(*this == other); }

private:
	TableCursor m_cursor;
	mutable std::optional<value_type> m_current;
};

template <typename Step>
class TableRange {
public:
	explicit TableRange(LuaRef table) : m_table(std::move(table)) {}

	[[nodiscard]] TableIterator<Step> begin() const { return TableIterator<Step>(m_table); }
	[[nodiscard]] TableIterator<Step> end() const { return {}; }

private:
	LuaRef m_table; // the range may come from a temporary LuaRef
};

template <typename Key, typename Value>
struct FieldStep {
	using value_type = std::pair<Key, Value>;

	static void read(TableCursor& cursor, std::optional<value_type>& result) {
		assertOwnedIteration<Key>();
		assertOwnedIteration<Value>();
		lua_State* state = cursor.nextField();
		if (state == nullptr) return;
		const StackGuard guard(state, 2); // key and value
		std::optional<Key> key = Stack<Key>::tryGet(state, -2);
		if (!key) {
			throw TypeMismatchException(Basics::getTypeFor<Key>(), Basics::getType(state, -2),
			                            ("key of " + TableCursor::fieldName(state, -2)).c_str());
		}
		std::optional<Value> value = Stack<Value>::tryGet(state, -1);
		if (!value) {
			throw TypeMismatchException(Basics::getTypeFor<Value>(), Basics::getType(state, -1),
			                            TableCursor::fieldName(state, -2).c_str());
		}
		result.emplace(std::move(*key), std::move(*value));
	}
};

template <typename T>
struct ElementStep {
	using value_type = T;

	static void read(TableCursor& cursor, std::optional<T>& result) {
		assertOwnedIteration<T>();
		lua_State* state = cursor.nextElement();
		if (state == nullptr) return;
		const StackGuard guard(state);
		std::optional<T> value = Stack<T>::tryGet(state, -1);
		if (!value) {
			throw TypeMismatchException(Basics::getTypeFor<T>(), Basics::getType(state, -1),
			                            cursor.elementName().c_str());
		}
		result.emplace(std::move(*value));
	}
};

} // namespace detail

template <typename Key, typename Value>
detail::TableRange<detail::FieldStep<Key, Value>> LuaRef::fields() const {
	checkTable();
	return detail::TableRange<detail::FieldStep<Key, Value>>(*this);
}

template <typename T>
detail::TableRange<detail::ElementStep<T>> LuaRef::elements() const {
	checkTable();
	return detail::TableRange<detail::ElementStep<T>>(*this);
}

} // namespace Lua

#endif // LUAEMBED_LUAREF_HPP
