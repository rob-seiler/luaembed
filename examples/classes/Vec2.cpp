#include "Vec2.hpp"

#include <luaembed/Bind.hpp>

#include <algorithm>
#include <cstdlib>

int Vec2::steps() const { return std::max(std::abs(x), std::abs(y)); }

Vec2 Vec2::direction() const {
	const auto sign = [](int v) { return (v > 0) - (v < 0); };
	return {sign(x), sign(y)};
}

std::string Vec2::toString() const {
	return '(' + std::to_string(x) + ", " + std::to_string(y) + ')';
}

// What scripts see of it. Operators and toString() need no line.
void Lua::Describe<Vec2>::members(Lua::Metatable<Vec2>& mt) {
	mt.constructor<int, int>();
	mt.property<&Vec2::x>("x");
	mt.property<&Vec2::y>("y");
	mt.method<&Vec2::steps>("steps");
	mt.method<&Vec2::direction>("direction");
}
