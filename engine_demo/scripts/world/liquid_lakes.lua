-- Six lakes round the camera, one per liquid: water, lava, acid, mercury, oil and plasma. The camera turns slowly past
-- them; the clear ones show their bed and the rock in them, all mirror the landmark behind them, the glowing ones light
-- their banks. Escape returns to the hub.
-- Demonstrates: transform.set_rotation over the lakes (`PlanetRiver`) of a `Planet`.

properties = {
    { name = "turn_seconds", type = "number", default = 60 },
    { name = "pitch", type = "number", default = -0.27 },
}

local lakes = { "water", "lava", "acid", "mercury", "oil", "plasma" }
local angle = 0
local leaving = false

function on_update(dt)
    angle = (angle + dt * 2 * math.pi / turn_seconds) % (2 * math.pi)
    transform.set_rotation(entity_id, pitch, angle, 0)
    gamestate.set("lakes_facing", lakes[math.floor(angle / (2 * math.pi) * #lakes + 0.5) % #lakes + 1])
    if not leaving and input.is_action_just_pressed("pause") then
        leaving = true
        scene.transition_to("scenes/world_map.owl", "fade_out", 0.3)
    end
end
