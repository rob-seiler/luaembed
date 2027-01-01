#include <Stack.hpp>

#include <Basics.hpp>

namespace Lua {

void Stack<const std::string&>::push(lua_State* state, const std::string& value) {
	Basics::pushString(state, value.c_str(), value.length());
}

} // namespace Lua