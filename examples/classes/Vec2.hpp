#ifndef LUAEMBED_EXAMPLES_CLASSES_VEC2_HPP
#define LUAEMBED_EXAMPLES_CLASSES_VEC2_HPP

#include <luaembed/Describe.hpp>

#include <string>

// A field of the board, or a way between two.
struct Vec2 {
	int x = 0;
	int y = 0;

	Vec2() = default;
	Vec2(int ax, int ay) : x(ax), y(ay) {}

	Vec2 operator+(const Vec2& o) const { return {x + o.x, y + o.y}; }
	Vec2 operator-(const Vec2& o) const { return {x - o.x, y - o.y}; }
	Vec2 operator*(int f) const { return {x * f, y * f}; }
	bool operator==(const Vec2& o) const { return x == o.x && y == o.y; }

	int steps() const;      // moves needed, diagonal ones included
	Vec2 direction() const; // the first of them
	std::string toString() const;
};

template <>
struct Lua::Describe<Vec2> {
	static constexpr const char* name = "Vec2";
	static void members(Lua::Metatable<Vec2>& mt);
};

#endif // LUAEMBED_EXAMPLES_CLASSES_VEC2_HPP
