#include <Arguments.hpp>

#include <stdexcept>

namespace Lua {

void Arguments::checkMissing(int i) const {
	if (i < 1) throw std::out_of_range("Lua::Arguments: arguments count from 1");
	// Values the function pushed itself would be read as arguments.
	if (Basics::getStackTop(m_range.state) >= m_range.first + i - 1) {
		throw std::out_of_range("Lua::Arguments: no such argument, and the stack holds other values");
	}
}

} // namespace Lua
