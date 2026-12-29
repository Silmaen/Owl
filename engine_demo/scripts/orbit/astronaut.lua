-- An astronaut floating by the carousel of the planet walk: it holds on to the turning pad, rides it round, then lets go
-- and drifts off with the velocity the pad gave it.
-- Demonstrates: CharacterController freeFloat, physics.character_grab / character_release, physics.get_character_velocity.

local held = 0
local time_held = 0

function on_create()
    held = scene.find_entity("CarouselPad")
    if held ~= 0 then
        physics.character_grab(entity_id, held, 0, 1.5, 0)
    end
end

-- On the fixed tick: the hold lasts three seconds of the simulation whatever the frame rate.
function on_tick(dt)
    if held == 0 then
        return
    end
    time_held = time_held + dt
    if time_held > 3 then
        physics.character_release(entity_id)
        held = 0
    end
end

function on_late_update(dt)
    local vx, vy, vz = physics.get_character_velocity(entity_id)
    gamestate.set("astronaut_speed", math.sqrt(vx * vx + vy * vy + vz * vz))
    gamestate.set("astronaut_held", held ~= 0 and 1 or 0)
end
