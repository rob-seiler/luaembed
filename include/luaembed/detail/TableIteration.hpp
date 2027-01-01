#ifndef LUAEMBED_DETAIL_TABLEITERATION_HPP
#define LUAEMBED_DETAIL_TABLEITERATION_HPP

// Internal header: the ranges LuaRef::fields and LuaRef::elements return.

#include "../Basics.hpp"
#include "../LuaRef.hpp"
#include "../Stack.hpp"
#include "../StackGuard.hpp"
#include "../TypeMismatchException.hpp"
#include "TypeTraits.hpp"

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string>
#include <utility>

struct lua_State;

namespace Lua {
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

#endif // LUAEMBED_DETAIL_TABLEITERATION_HPP
