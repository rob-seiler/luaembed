#include <Value.hpp>

#include <Stack.hpp>
#include <State.hpp>
#include <StackGuard.hpp>
#include <detail/Convert.hpp>

#include <lua/lua.hpp>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace {

struct Comparator {
    template<typename T>
    bool operator()(const T& lhs, const T& rhs) const {
        return lhs < rhs;
    }

    // Special handling for non-comparable types or types needing special comparison
    bool operator()(const void* lhs, const void* rhs) const { return lhs < rhs; }
	bool operator()(const std::nullptr_t&, const std::nullptr_t&) const { return false; }

    // Fallback for different types
    template<typename T, typename U>
    bool operator()(const T&, const U&) const { return false; }
};

// Exact comparison of an integer with a float, as Lua compares mixed
// subtypes (no rounding of large integers): -1, 0 or 1. @p d is not nan.
int compareIntFloat(int64_t i, double d) {
	if (d >= 9223372036854775808.0) return -1;
	if (d < -9223372036854775808.0) return 1;
	const double floor = std::floor(d); // within int64 range now
	const auto fi = static_cast<int64_t>(floor);
	if (i != fi) return i < fi ? -1 : 1;
	return floor == d ? 0 : -1; // i == floor(d) < d
}

// -1, 0 or 1 for two values of one type (not nan).
template <typename T>
int threeWay(T a, T b) {
	return static_cast<int>(a > b) - static_cast<int>(a < b);
}

// Numeric comparison of two numbers of either subtype. False if unordered (nan).
bool compareNumbers(const Lua::Value::Variant& a, const Lua::Value::Variant& b, int& result) {
	const auto* ai = std::get_if<int64_t>(&a);
	const auto* bi = std::get_if<int64_t>(&b);
	if (ai && bi) {
		result = threeWay(*ai, *bi);
		return true;
	}
	if (ai) {
		const double bd = std::get<double>(b);
		if (std::isnan(bd)) return false;
		result = compareIntFloat(*ai, bd);
		return true;
	}
	const double ad = std::get<double>(a);
	if (std::isnan(ad)) return false;
	if (bi) {
		result = -compareIntFloat(*bi, ad);
		return true;
	}
	const double bd = std::get<double>(b);
	if (std::isnan(bd)) return false;
	result = threeWay(ad, bd);
	return true;
}

} //namespace anonymous

namespace Lua {

Value::Value() : m_value(nullptr), m_type(Type::Nil) {}

std::string Value::toString() const {
	switch (m_type) {
		case Type::Boolean: return std::get<bool>(m_value) ? "true" : "false";
		case Type::LightUserData: return "lightuserdata";
		case Type::Number: 
			if (std::holds_alternative<int64_t>(m_value)) {
				return std::to_string(std::get<int64_t>(m_value));
			} else {
				// As Lua's tostring: "%.14g", and a float that looks like an
				// integer keeps its subtype visible ("2.0").
				char buffer[64];
				std::snprintf(buffer, sizeof(buffer), "%.14g", std::get<double>(m_value));
				std::string text(buffer);
				if (text.find_first_not_of("-0123456789") == std::string::npos) text += ".0";
				return text;
			}
		case Type::String: return std::get<std::string>(m_value);
		case Type::Nil: return "nil";
		case Type::Table:
		case Type::Function:
		case Type::UserData:
		case Type::Thread: 
		case Type::None:
			break;
	}
	return Lua::toString(m_type);
}

Value Value::fromStack(int index, State& state) {
	return fromStack(index, state.getState());
}

namespace {
constexpr int kMaxTableDepth = 100;

bool copyTable(lua_State* state, int index, int depth, std::map<Value, Value>& out);

// Copies the value at @p index, @p depth tables deep; false if tables nest
// deeper than kMaxTableDepth. What has no Value form leaves @p out nil.
bool copyValue(lua_State* state, int index, int depth, Value& out) {
	switch (Basics::getType(state, index)) {
		case Type::Boolean:
			out = Value(Basics::asBoolean(state, index));
			break;
		case Type::Number:
			if (Basics::isInteger(state, index)) {
				out = Value(Basics::asInteger(state, index));
			} else {
				out = Value(Basics::asNumber(state, index));
			}
			break;
		case Type::String: {
			size_t len = 0;
			const char* text = Basics::asString(state, index, &len);
			out = Value(std::string(text, len)); // keeps embedded zeros
			break;
		}
		case Type::LightUserData:
			out = Value(Basics::asUserData(state, index));
			break;
		case Type::Table: {
			std::map<Value, Value> table;
			if (!copyTable(state, index, depth + 1, table)) return false;
			out = Value(std::move(table));
			break;
		}
		case Type::Nil:
		case Type::Function:
		case Type::UserData:
		case Type::Thread:
		case Type::None:
			break;
	}
	return true;
}

bool copyTable(lua_State* state, int index, int depth, std::map<Value, Value>& out) {
	// Each level holds a key and a value on the Lua stack and a few C++
	// frames: bound both (a cycle would otherwise overrun the Lua stack).
	if (depth > kMaxTableDepth || !lua_checkstack(state, 3)) return false;
	const int table = lua_absindex(state, index);
	const StackGuard guard(state, 0); // drops key and value on an early exit
	lua_pushnil(state);
	while (lua_next(state, table) != 0) {
		// A function, userdata or thread key has no Value form: it would
		// read as nil, collide with other such keys and refuse to be written
		// back. Skip the entry (#75).
		const int keyType = lua_type(state, -2);
		if (keyType != LUA_TFUNCTION && keyType != LUA_TUSERDATA && keyType != LUA_TTHREAD) {
			Value key;
			Value value;
			if (!copyValue(state, -2, depth, key) || !copyValue(state, -1, depth, value)) return false;
			out.insert_or_assign(std::move(key), std::move(value));
		}
		lua_pop(state, 1); // the value; the key drives the next lua_next
	}
	return true;
}

// Whether the value itself, not what a table holds, has a Value form.
bool isPlainData(lua_State* state, int index) {
	const Type type = Basics::getType(state, index);
	return type != Type::Function && type != Type::UserData && type != Type::Thread;
}

// lua_rawset raises for these, unprotected.
bool isValidKey(const Value& key) {
	if (key.getType() == Type::Nil) return false;
	return !key.isDouble() || !std::isnan(key.get<double>());
}
} // namespace

Value Value::fromStack(int index, lua_State* state) {
	Value result;
	if (!copyValue(state, index, 0, result)) {
		throw std::runtime_error("Lua::Value: table nested too deeply (or cyclic)");
	}
	return result;
}

void Stack<Value>::push(lua_State* state, const Value& value) {
	Value::toStack(value, state);
}

std::optional<Value> Stack<Value>::tryGet(lua_State* state, int index) {
	std::optional<Value> result;
	if (!isPlainData(state, index)) return result;
	if (!copyValue(state, index, 0, result.emplace())) result.reset();
	return result;
}

Value Stack<Value>::get(lua_State* state, int index) {
	std::optional<Value> value = tryGet(state, index);
	if (!value) {
		// Nothing to destroy here: raising may not run destructors.
		if (isPlainData(state, index)) {
			luaL_argerror(state, index, "table nested too deeply (or cyclic)");
		}
		const char* const name = "plain data";
		detail::raiseNoAlternative(state, index, &name, 1);
	}
	return std::move(*value);
}

Value::ErrorCode Value::toStack(const Value& generic, State& state) {
	return toStack(generic, state.getState());
}
Value::ErrorCode Value::toStack(const Value& generic, lua_State* state) {
	switch (generic.getType()) {
		case Type::Nil:	Basics::pushNil(state);	break;
		case Type::Boolean: Basics::pushBoolean(state, generic.get<bool>()); break;
		case Type::Number:
			if (generic.isInteger()) {
				Basics::pushInteger(state, generic.get<int64_t>());
			} else {
				Basics::pushNumber(state, generic.get<double>());
			}
			break;
		case Type::String: {
			const std::string& text = std::get<std::string>(generic.m_value);
			Basics::pushString(state, text.data(), text.size());
			break;
		}
		case Type::LightUserData: Basics::pushLightUserData(state, generic.get<void*>()); break;
		case Type::Table: {
			// A new table per level: a key and a value of each enclosing level
			// are on the stack, so check the room for this one's.
			if (!lua_checkstack(state, 3)) {
				throw std::runtime_error("Lua::Value: table nested too deeply");
			}
			const auto& map = std::get<std::map<Value, Value>>(generic.m_value);
			StackGuard guard(state, 0); // drops what was pushed if writing throws
			lua_createtable(state, 0, static_cast<int>(map.size()));
			for (const auto& [key, value] : map) {
				if (!isValidKey(key)) {
					throw std::invalid_argument("Lua::Value: a table key cannot be nil or NaN");
				}
				if (toStack(key, state) != ErrorCode::NoError || toStack(value, state) != ErrorCode::NoError) {
					throw std::invalid_argument("Lua::Value: unsupported type in a table");
				}
				lua_rawset(state, -3);
			}
			guard.release();
			break;
		}
		case Type::Function:
		case Type::UserData:
		case Type::Thread:
		case Type::None:
			return ErrorCode::TypeNotSupported;
	}
	return ErrorCode::NoError;
}

bool Value::isInteger() const { return std::holds_alternative<int64_t>(m_value); }
bool Value::isDouble() const { return std::holds_alternative<double>(m_value); }
bool Value::isTable() const { return std::holds_alternative<std::map<Value, Value>>(m_value); }

// Numbers compare by value across subtypes, as in Lua: 1 == 1.0, and a
// table key read as 1 finds an entry stored as Value(1.0).
bool Value::operator==(const Value& other) const {
	if (m_type != other.m_type) return false;
	if (m_type == Type::Number) {
		int result = 0;
		return compareNumbers(m_value, other.m_value, result) && result == 0;
	}
	return m_value == other.m_value;
}

bool Value::operator<(const Value& other) const {
	if (m_type != other.m_type) return m_type < other.m_type;
	if (m_type == Type::Number) {
		int result = 0;
		if (compareNumbers(m_value, other.m_value, result)) return result < 0;
		// nan is unordered; sort it after every number (nan ~ nan) so that
		// std::map<Value, Value> keeps a strict weak ordering.
		const auto isNan = [](const Variant& v) {
			const auto* d = std::get_if<double>(&v);
			return d && std::isnan(*d);
		};
		return !isNan(m_value) && isNan(other.m_value);
	}
	return std::visit(Comparator{}, m_value, other.m_value);
}

} // namespace Lua