-- The rules of the game. The classes are C++, and so is roll(sides), the dice.
-- Ada wants to get home, a wolf is in the way.

local home = Vec2(12, 0)

hero = Player("Ada", Vec2(0, 0))
hero.velocity = Vec2(1, 0)
world:add(hero)
world:add(Enemy("Wolf", Vec2(7, 4), 6))

-- C++ and Lua hold the same object.
local wolf = world:findEnemy("Wolf")
wolf.pos.x = wolf.pos.x + 1

world:onThink(function(enemy, player)
    local way = player.pos - enemy.pos
    if way:steps() <= 6 and roll(6) > 1 then -- on a 1 it loses the scent
        enemy.mood = Mood.Chasing
        enemy.velocity = way:direction()
    else
        enemy.mood = Mood.Idle
        enemy.velocity = Vec2(0, 0)
    end
end)

world:onContact(function(enemy, player)
    local bite = roll(enemy.strength)
    player:damage(bite)
    print("  " .. enemy.name .. " bites (" .. bite .. ") and runs back")
    enemy.pos = enemy.pos - (player.pos - enemy.pos):direction() * 3
    enemy.mood = Mood.Idle
    if player.health == 0 then
        world:finish(enemy.name .. " wins.")
    end
end)

world:onTurnEnd(function(player)
    if player.pos == home then
        world:finish(player.name .. " is home and wins!")
    end
end)

-- Mistakes are errors with a message, not undefined behaviour. These three are
-- made on purpose.
local function mistake(f)
    local ok, message = pcall(f)
    print("  " .. (ok and "not refused?" or message))
end
print("Three mistakes, caught by the script:")
mistake(function() hero.health = 100 end)
mistake(function() wolf.mood = Mood.Chasng end)
mistake(function() hero:damage("a lot") end)
