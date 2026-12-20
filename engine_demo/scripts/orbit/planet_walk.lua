-- A character walking round a small planet: its `CharacterController` stands on the ball, its up is the opposite of the
-- radial gravity of the `GravitySource`, so walking ahead goes round the planet and the character stays upright. After
-- `walk_delay` seconds it walks, and it jumps once after `jump_delay` seconds.
-- Demonstrates: physics.set_character_input, physics.is_character_grounded, physics.get_character_up, gamestate.

properties = {
    { name = "walk_delay", type = "float", default = 0.5, min = 0 },
    { name = "jump_delay", type = "float", default = 3.0, min = 0 },
}

local elapsed = 0
local jumped = false

function on_create()
    gamestate.set("walk_grounded", 0)
    gamestate.set("walk_up_y", 1.0)
    gamestate.set("walk_up_z", 0.0)
    gamestate.set("walk_jumped", 0)
end

function on_tick(dt)
    elapsed = elapsed + dt
    gamestate.set("walk_grounded", physics.is_character_grounded(entity_id) and 1 or 0)
    if elapsed < walk_delay then
        return
    end
    local jump = not jumped and elapsed >= jump_delay
    if jump then
        jumped = true
        gamestate.set("walk_jumped", 1)
    end
    physics.set_character_input(entity_id, 0, 1, jump)
    local _, up_y, up_z = physics.get_character_up(entity_id)
    gamestate.set("walk_up_y", up_y)
    gamestate.set("walk_up_z", up_z)
end
