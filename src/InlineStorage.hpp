#ifndef LUAEMBED_SRC_INLINESTORAGE_HPP
#define LUAEMBED_SRC_INLINESTORAGE_HPP

#include <cstdint>
#include <string>

namespace Lua {
namespace detail {

// Detects whether s.data() points into the std::string object itself (Short
// String Optimization). Portable across libstdc++, libc++ and MSVC. uintptr_t
// conversion sidesteps the UB of comparing pointers from different objects.
// RawStack::pushExternalString copies such a string, State::transferOwnership
// then has nothing to anchor.
inline bool hasInlineStorage(const std::string& s) {
	const auto data  = reinterpret_cast<std::uintptr_t>(s.data());
	const auto begin = reinterpret_cast<std::uintptr_t>(&s);
	return data >= begin && data < begin + sizeof(std::string);
}

} // namespace detail
} // namespace Lua

#endif // LUAEMBED_SRC_INLINESTORAGE_HPP
