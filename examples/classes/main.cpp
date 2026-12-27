// Binding classes: a small game world in C++ whose rules are written in Lua
// (game.lua). Each class has its own files: the header declares its
// Lua::Describe, the .cpp lists what scripts see. Only code that binds includes
// <luaembed/Bind.hpp>.
//
// Shows operators, properties, inheritance, an enum, overloads, objects
// shared between C++ and Lua, Lua functions as event handlers, and a C++
// lambda as a Lua function.
//
//   LuaExample_classes [seed]    the same seed plays the same game

#include "Enemy.hpp"
#include "Player.hpp"
#include "Vec2.hpp"
#include "World.hpp"

#include <luaembed/Bind.hpp>
#include <luaembed/File.hpp>
#include <luaembed/ScriptError.hpp>
#include <luaembed/State.hpp>

#include <cstdlib>
#include <functional>
#include <iostream>
#include <memory>
#include <random>
#include <string>

int main(int argc, char** argv) {
	const unsigned seed = argc > 1 ? static_cast<unsigned>(std::strtoul(argv[1], nullptr, 10)) : std::random_device{}();
	std::mt19937 dice(seed);

	World world; // before the State: scripts refer to it
	Lua::State lua(Lua::State::LibBase);
	lua.binding.add<Vec2, Mood, Player, Enemy, World>(); // Entity comes along as a base
	lua.variables.write("world", std::ref(world)); // a reference, C++ keeps the object
	lua.binding.function("roll", [&dice](int sides) {
		if (sides < 1) throw Lua::ScriptError("roll: a die has at least one side");
		return std::uniform_int_distribution<int>(1, sides)(dice);
	});

	// The build copies the script next to the executable. An error, a missing
	// file included, is logged to std::cerr.
	const Lua::File script = Lua::File(argv[0]).parent_path() / "game.lua";
	if (lua.loadAndExecuteScript(script) != Lua::LuaError::Status::Ok) return 1;

	// The object the script made, not a copy.
	const auto hero = lua.variables.read<std::shared_ptr<Player>>("hero");
	const std::shared_ptr<Enemy> wolf = world.findEnemy("Wolf");
	if (!hero || !wolf) return 1;

	try {
		std::cout << "The game, seed " << seed << ":" << std::endl;
		for (int turn = 1; turn <= 100 && !world.isOver(); ++turn) {
			world.step(); // calls the script's handlers
			std::cout << "Turn " << turn << ": " << (*hero)->describe() << "; " << wolf->describe() << std::endl;
		}
		std::cout << world.result() << std::endl;
	} catch (const Lua::LuaException& e) {
		// A handler called from C++ reports its error as an exception.
		std::cerr << e.what() << '\n';
		return 1;
	}
	return world.isOver() ? 0 : 1;
}
