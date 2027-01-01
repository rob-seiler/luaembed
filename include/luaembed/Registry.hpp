#ifndef LUAEMBED_REGISTRY_HPP
#define LUAEMBED_REGISTRY_HPP

#include "Basics.hpp"
#include "ErrorHandling.hpp"
#include "Table.hpp"
#include "Stack.hpp"
#include "File.hpp"

#include <cmath>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

struct lua_State;

namespace Lua {

class Registry : public Table {
public:
	Registry(lua_State* L);

	// Scripts live in a private table of the registry, not in the registry
	// itself: its integer keys belong to luaL_ref (and LUA_RIDX_*), so a
	// script key 1 or 4 would replace Lua's or luaembed's own references.
	// @p chunkName as for State::load; null names the chunk after its source.
	// Keys: see assertKey. InvalidKey for a null C string or a NaN.
	template <typename T>
	LuaError::Status loadScript(T key, const char* src, const char* chunkName = nullptr) {
		assertKey<T>();
		if (isInvalidKey(key)) return LuaError::Status::InvalidKey;
		const LuaError::Status res = loadString(m_state, src, chunkName);
		if (res == LuaError::Status::Ok) storeLoaded(std::move(key));
		return res;
	}

	template <typename T>
	LuaError::Status loadScriptFromFile(T key, const File& path) {
		assertKey<T>();
		if (isInvalidKey(key)) return LuaError::Status::InvalidKey;
		const LuaError::Status res = loadFile(m_state, path);
		if (res == LuaError::Status::Ok) storeLoaded(std::move(key));
		return res;
	}

	template <typename T>
	LuaError::Status getScript(T key) {
		assertKey<T>();
		if (isInvalidKey(key)) return LuaError::Status::InvalidKey;
		Stack<T>::push(m_state, std::move(key));
		if (fetchScript(m_state) != Type::Function) {
			Basics::popStack(m_state, 1);
			return LuaError::Status::RuntimeError;
		}
		return LuaError::Status::Ok;
	}

	bool copyContent(Registry& other);

	// Public so State::loadAndExecuteScript(File) can share the same file-read
	// implementation — see Registry.cpp for why we don't delegate to
	// luaL_loadfile directly.
	static LuaError::Status loadFile(lua_State* state, const File& path);
	// Same for source text (State::loadAndExecuteScript(const char*),
	// State::load). Null @p chunkName: the source names the chunk; null
	// @p mode: any, both narrowed by StatePolicy::binaryChunks.
	static LuaError::Status loadString(lua_State* state, const char* src,
	                                   const char* chunkName = nullptr, const char* mode = nullptr);

private:
	template <typename T>
	static constexpr void assertKey() {
		static_assert(std::is_arithmetic_v<T> || std::is_enum_v<T> || std::is_same_v<T, std::string> ||
		              std::is_same_v<T, std::string_view> || std::is_same_v<T, const char*> ||
		              std::is_same_v<T, char*>,
		              "luaembed: a script key is a string, a number, an enum or a bool");
	}
	// A NaN or nil table key raises (unprotected here, so it would abort): a
	// NaN, or a null C string (pushed as nil).
	template <typename T>
	static bool isInvalidKey([[maybe_unused]] const T& key) noexcept {
		if constexpr (std::is_floating_point_v<T>) return std::isnan(key);
		else if constexpr (std::is_same_v<T, const char*> || std::is_same_v<T, char*>) return key == nullptr;
		else return false;
	}
	// [chunk] -> []: scripts[key] = chunk, for a key that is not invalid.
	template <typename T>
	void storeLoaded(T key) {
		Stack<T>::push(m_state, std::move(key));
		storeScript(m_state);
	}
	// [chunk, key] -> []: scripts[key] = chunk.
	static void storeScript(lua_State* state);
	// [key] -> [scripts[key]], returning its type.
	static Type fetchScript(lua_State* state);

	static bool isUserDefinedEntry(const Registry& registry);
	static void copyEntry(lua_State* src, lua_State* dst);
};

} // namespace Lua

#endif // LUAEMBED_REGISTRY_HPP
