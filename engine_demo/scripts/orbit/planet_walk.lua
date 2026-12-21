-- A character walking round a small planet: its `CharacterController` stands on the ball, its up is the opposite of the
-- radial gravity of the `GravitySource`, so walking ahead goes round the planet and the character stays upright. After
-- `walk_delay` seconds it walks, and it jumps once after `jump_delay` seconds.
-- The star sky and the exposure of the camera are set from here: the sky is dimmed to a night (`entity.set_environment_intensity`)
-- and the camera raised by half a stop (`entity.set_camera_exposure`).
-- Escape returns to the hub. Demonstrates: scene.transition_to, physics.set_character_input,
-- physics.is_character_grounded, physics.get_character_up, entity.set_environment_intensity,
-- entity.set_camera_exposure, gamestate.

properties = {
    { name = "walk_delay", type = "float", default = 0.5, min = 0 },
    { name = "jump_delay", type = "float", default = 3.0, min = 0 },
}

local elapsed = 0
local jumped = false
local leaving = false

function on_create()
    local sky = scene.find_entity("WalkSky")
    local camera = scene.find_entity("WalkCamera")
    if sky and camera then
        entity.set_environment_intensity(sky, 6000)
        entity.set_camera_exposure(camera, 0.5)
        gamestate.set("walk_sky_intensity", entity.get_environment_intensity(sky))
        gamestate.set("walk_exposure", entity.get_camera_exposure(camera))
    end
    gamestate.set("walk_grounded", 0)
    gamestate.set("walk_up_y", 1.0)
    gamestate.set("walk_up_z", 0.0)
    gamestate.set("walk_jumped", 0)
end

-- Escape (the pause action) goes back to the hub.
function on_update(dt)
    if not leaving and input.is_action_just_pressed("pause") then
        leaving = true
        scene.transition_to("scenes/world_map.owl", "fade_out", 0.3)
    end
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
