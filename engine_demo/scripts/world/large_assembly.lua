-- A craft of 500 parts (the hull and its parts, one rigid assembly) coasting through the air of a large world. Each tick
-- the script reads every part at once (`physics.read_parts`, with the air density and the wind at each part), computes
-- the drag of each part against the air and pushes them all in one call (`physics.add_part_forces`): the craft slows
-- down and turns into the wind. The sensor dish on top turns on its mast. Escape returns to the hub.
-- Demonstrates: physics.get_parts, physics.read_parts, physics.add_part_forces, transform.set_rotation.

properties = {
    { name = "drag_area", type = "number", default = 0.01 },
    { name = "launch_speed", type = "number", default = 12 },
    { name = "dish", type = "string", default = "AssemblyDish" },
}

local state = nil
local fx, fy, fz = {}, {}, {}
local dish_id = 0
local dish_angle = 0
local leaving = false
local ticks = 0

function on_create()
    dish_id = scene.find_entity(dish)
    physics.set_velocity(entity_id, launch_speed, 0, 0)
    gamestate.set("assembly_parts", #physics.get_parts(entity_id))
    gamestate.set("assembly_launch_speed", launch_speed)
end

function on_tick(dt)
    state = physics.read_parts(entity_id, state, true)
    local vx, vy, vz, rho = state.vx, state.vy, state.vz, state.density
    local wx, wy, wz = state.wind_x, state.wind_y, state.wind_z
    for i = 1, state.count do
        local ax, ay, az = vx[i] - wx[i], vy[i] - wy[i], vz[i] - wz[i]
        local drag = -0.5 * rho[i] * drag_area * math.sqrt(ax * ax + ay * ay + az * az)
        fx[i], fy[i], fz[i] = drag * ax, drag * ay, drag * az
    end
    physics.add_part_forces(entity_id, fx, fy, fz)
    ticks = ticks + 1
    gamestate.set("assembly_ticks", ticks)
    gamestate.set("assembly_read_count", state.count)
    gamestate.set("assembly_density_milli", math.floor(rho[1] * 1000 + 0.5))
    local sx, sy, sz = physics.get_velocity(entity_id)
    gamestate.set("assembly_speed_cm", math.floor(math.sqrt(sx * sx + sy * sy + sz * sz) * 100 + 0.5))
end

function on_update(dt)
    if dish_id ~= 0 then
        dish_angle = dish_angle + dt * 0.8
        transform.set_rotation(dish_id, 0, dish_angle, 0)
    end
    if not leaving and input.is_action_just_pressed("pause") then
        leaving = true
        scene.transition_to("scenes/world_map.owl", "fade_out", 0.3)
    end
end
