-- A cold capsule behind a heat shield, flying through the air of a large world. The engine computes the drag and the lift
-- of each part (`AeroSurface`) and the heat the air gives it (`ThermalPart`) from the area it shows to the wind: the
-- shield takes both, the body in its wake stays cold. The shield glows with its heat (`PartLook` in the scene); the
-- script frosts the cold parts and blackens each fin by the load through its link, the capsule staying one merged mesh.
-- Demonstrates: physics.read_exposed_areas, physics.read_temperatures, physics.read_part_loads, physics.set_part_looks.

properties = {
    { name = "launch_speed", type = "number", default = 14 },
    { name = "shield", type = "string", default = "CapsuleShield" },
    { name = "cold", type = "number", default = 150 },
    { name = "hot", type = "number", default = 290 },
    { name = "fin_strength", type = "number", default = 40 },
}

local parts = {}
local shield_index = 1
local state, areas, heat, loads = nil, nil, nil, nil
local soot, frost = {}, {}

function on_create()
    physics.set_velocity(entity_id, launch_speed, 0, 0)
    parts = physics.get_parts(entity_id)
    local shield_id = scene.find_entity(shield)
    for i = 1, #parts do
        if parts[i] == shield_id then
            shield_index = i
        end
    end
end

-- White with frost at the cold temperature, bare from a quarter of the way to the hot one.
local function frost_at(kelvin)
    local warmth = (kelvin - cold) / (hot - cold)
    return 0.8 * math.max(0, math.min(1, 1 - 4 * warmth))
end

function on_tick(dt)
    state = physics.read_parts(entity_id, state, true)
    local vx, vy, vz = state.vx[1], state.vy[1], state.vz[1]
    -- The way the air goes past the capsule: the wind minus its velocity.
    areas = physics.read_exposed_areas(entity_id, state.wind_x[1] - vx, state.wind_y[1] - vy, state.wind_z[1] - vz, areas)
    heat = physics.read_temperatures(entity_id, heat)
    loads = physics.read_part_loads(entity_id, loads)
    for i = 1, heat.count do
        local bare = i == 1 or i == shield_index
        frost[i] = bare and frost_at(heat.temperature[i]) or 0
        -- Black at the strength of the link, in newtons.
        soot[i] = bare and 0 or math.min(1, loads.force[i] / fin_strength)
    end
    physics.set_part_looks(entity_id, nil, soot, frost)
    gamestate.set("capsule_shield_newtons", math.floor(loads.force[shield_index] + 0.5))
    gamestate.set("capsule_shield_cm2", math.floor(areas.area[shield_index] * 10000 + 0.5))
    gamestate.set("capsule_body_cm2", math.floor(areas.area[1] * 10000 + 0.5))
    gamestate.set("capsule_speed_cm", math.floor(math.sqrt(vx * vx + vy * vy + vz * vz) * 100 + 0.5))
    gamestate.set("capsule_shield_kelvin", math.floor(heat.temperature[shield_index] + 0.5))
    gamestate.set("capsule_body_kelvin", math.floor(heat.temperature[1] + 0.5))
end
