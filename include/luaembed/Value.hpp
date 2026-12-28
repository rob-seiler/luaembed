#ifndef LUAEMBED_VALUE_HPP
#define LUAEMBED_VALUE_HPP

#include "Type.hpp"
#include "Basics.hpp"
#include "detail/Convert.hpp"
#include <cmath>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <variant>

struct lua_State;

namespace Lua {

class State;

/// A copy of a Lua value in C++: nil, a boolean, a number, a string, light
/// userdata or a table of these, nested. LuaRef refers to a value in Lua.
class Value {
public:
	using Variant = std::variant<std::nullptr_t, bool, int64_t, double, std::string, void*, std::map<Value, Value>>;

	enum class ErrorCode {
		NoError,
		NoTable,
		TypeNotSupported
	};

	Value();

	template<typename T, typename = std::enable_if_t<std::is_integral<T>::value>>
	Value(T val) : m_value(static_cast<int64_t>(val)), m_type(Type::Number) { }
	Value(bool val) : m_value(val), m_type(Type::Boolean) { }
	Value(float val) : m_value(static_cast<double>(val)), m_type(Type::Number) { }
	Value(double val) : m_value(val), m_type(Type::Number) { }
	/// A null pointer is nil, like Value(nullptr).
	Value(const char* val)
	    : m_value(val != nullptr ? Variant(std::string(val)) : Variant(nullptr)),
	      m_type(val != nullptr ? Type::String : Type::Nil) { }
	Value(const std::string& val) : m_value(val), m_type(Type::String) { }
	Value(void* val) : m_value(val), m_type(Type::LightUserData) { }
	Value(std::nullptr_t) : m_value(nullptr), m_type(Type::Nil) { }
	Value(std::map<Value, Value> val) : m_value(val), m_type(Type::Table) { }
	Value(const Value& other) : m_value(other.m_value), m_type(other.m_type) { }

	/**
	 * @brief The value as T. A Lua number keeps its subtype (isInteger /
	 *        isDouble); get converts between them when the value fits: an
	 *        integer to a floating-point T, a float with an exact integer
	 *        value to an integral T. A number that does not fit T throws
	 *        std::out_of_range; any other type mismatch throws
	 *        std::bad_variant_access.
	 */
	template <typename T>
	T get() const {
		if constexpr (std::is_arithmetic_v<T> && !std::is_same_v<T, bool>) {
			return numberAs<T>();
		} else {
			return std::get<T>(m_value);
		}
	}

	Value get(Value key) const {
		if (m_type != Type::Table) {
			return Value();
		}
		return std::get<std::map<Value, Value>>(m_value).at(key);
	}

	template <typename T>
	void set(T val) {
		m_value = val;
		m_type = Basics::getTypeFor<T>();
	}

	Type getType() const { return m_type; }

	std::string toString() const;

	static Value fromStack(int index, State& state);
	static Value fromStack(int index, lua_State* state);

	/**
	 * @brief Pushes the Value object onto the Lua stack; a table as a new
	 *        table (nested tables too). Throws std::invalid_argument for a
	 *        nil or NaN key in a table.
	 */
	static ErrorCode toStack(const Value& generic, State& state);
	static ErrorCode toStack(const Value& generic, lua_State* state);

	bool isInteger() const;
	bool isDouble() const;
	bool isTable() const;
	bool operator==(const Value& other) const;
	bool operator<(const Value& other) const;
	Value& operator=(const Value& other);

private:
	template <typename T>
	T numberAs() const {
		if (const auto* i = std::get_if<int64_t>(&m_value)) {
			if constexpr (std::is_floating_point_v<T>) {
				return static_cast<T>(*i);
			} else {
				constexpr detail::IntegerRange range = detail::integerRange<T>();
				if (*i < range.min || *i > range.max) {
					throw std::out_of_range("Lua::Value: integer out of range");
				}
				return static_cast<T>(*i);
			}
		}
		const double d = std::get<double>(m_value);
		if constexpr (std::is_floating_point_v<T>) {
			if (std::isfinite(d) && std::fabs(d) > detail::floatLimit<T>()) {
				throw std::out_of_range("Lua::Value: number out of range");
			}
			return static_cast<T>(d);
		} else {
			std::int64_t i = 0;
			if (!detail::doubleToInteger(d, detail::integerRange<T>(), i)) {
				throw std::out_of_range("Lua::Value: number has no integer representation in range");
			}
			return static_cast<T>(i);
		}
	}

	Variant m_value;
	Type m_type;
};

/// The former name of Value; removed in v0.6.
using Generic = Value;

template <>
inline const std::map<Value, Value>& Value::get<const std::map<Value, Value>&>() const {
	return std::get<std::map<Value, Value>>(m_value);
}

namespace detail {
/// Copies the table at @p index (nested tables included). Entries with a
/// function, userdata or thread key are skipped (no Value form); such
/// values read as nil. Throws
/// std::runtime_error for nesting deeper than 100 levels, which covers
/// cycles (t.self = t has no finite copy). @p depth: nesting so far.
std::map<Value, Value> readGenericTable(lua_State* state, int index, int depth = 0);
} // namespace detail

} // namespace Lua

#endif // LUAEMBED_VALUE_HPP
