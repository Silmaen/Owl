-- Acceptance of a vehicle of two hundred parts at the scale of a planet: a turning planet of 600 km with air, a moon
-- of 200 km on an orbit 12 000 km away, both with relief and collision. The vehicle is built in game: a hull with 199
-- sockets, a part snapped on each (`socket.attach`) and merged into the hull's body (`physics.attach`). The first key
-- the scenario holds picks the run: 1 takes off from the turning ground into orbit, 2 lands from a low orbit on the
-- relief of the moon, 3 saves in orbit, reloads and leaves again, 4 writes the built vehicle as a prefab and flies the
-- copy. The engines are ideal: a force at the centre of mass, the hull turned toward it. The camera rides with the
-- vehicle, so the floating origin keeps it near zero.

local HULL = "vehicles/vehicle_hull.owlprefab"
local PART = "vehicles/vehicle_part.owlprefab"
local PART_COUNT = 199
local THRUST = 30 -- metres per second squared
local PLANET_MU = 9.81 * 600000 * 600000
local MOON_MU = 1.63 * 200000 * 200000

local planet_id, moon_id, camera_id = 0, 0, 0
local hull_id = 0
local parts = {}
local mode = 0
local state = "pick"
local ticks = 0
local phase_ticks = 0

-- Vectors -------------------------------------------------------------------------------------------------------------

local function sub(ax, ay, az, bx, by, bz)
    return ax - bx, ay - by, az - bz
end

local function len(x, y, z)
    return math.sqrt(x * x + y * y + z * z)
end

local function unit(x, y, z)
    local l = len(x, y, z)
    if l <= 0 then
        return 0, 0, 0
    end
    return x / l, y / l, z / l
end

local function dot(ax, ay, az, bx, by, bz)
    return ax * bx + ay * by + az * bz
end

local function cross(ax, ay, az, bx, by, bz)
    return ay * bz - az * by, az * bx - ax * bz, ax * by - ay * bx
end

-- The vehicle ---------------------------------------------------------------------------------------------------------

-- The hull and its parts, far over the planet; the parts snap on their sockets now and join the body at the next tick.
local function spawn_vehicle()
    hull_id = scene.spawn_prefab(HULL, 0, 0, 50000)
    parts = {}
    for index = 0, PART_COUNT - 1 do
        local part = scene.spawn_prefab(PART, 0, 0, 50000)
        socket.attach(part, hull_id, string.format("s%03d", index))
        parts[#parts + 1] = part
    end
end

local function merge_parts()
    for _, part in ipairs(parts) do
        physics.attach(part)
    end
end

-- Parts moved by the hull's body.
local function assembled()
    local count = 0
    for _, part in ipairs(parts) do
        if physics.get_assembly(part) == hull_id then
            count = count + 1
        end
    end
    return count
end

local function place(x, y, z, rx, vx, vy, vz)
    local ox, oy, oz = scene.get_world_origin()
    physics.set_transform(hull_id, x - ox, y - oy, z - oz, rx, 0, 0)
    physics.set_velocity(hull_id, vx, vy, vz)
    physics.set_angular_velocity(hull_id, 0, 0, 0)
end

-- The hull's +Y axis in the world, from its Euler angles (Rz * Ry * Rx).
local function hull_up()
    local rx, ry, rz = transform.get_rotation(hull_id)
    local cx, sx = math.cos(rx), math.sin(rx)
    local cy, sy = math.cos(ry), math.sin(ry)
    local cz, sz = math.cos(rz), math.sin(rz)
    return cz * sy * sx - sz * cx, sz * sy * sx + cz * cx, cy * sx
end

-- Turns the hull toward a direction, and pushes along it with an acceleration.
local function push(dx, dy, dz, acceleration)
    local ux, uy, uz = hull_up()
    local wx, wy, wz = cross(ux, uy, uz, dx, dy, dz)
    physics.set_angular_velocity(hull_id, 2 * wx, 2 * wy, 2 * wz)
    if acceleration > 0 then
        local force = physics.get_mass(hull_id) * acceleration
        physics.add_force(hull_id, dx * force, dy * force, dz * force)
    end
end

-- Position and velocity of the hull relative to a body (the velocity of its ground for a planet).
local function relative_to(body_id)
    local px, py, pz = transform.get_world_position(hull_id)
    local cx, cy, cz = transform.get_world_position(body_id)
    local vx, vy, vz = physics.get_velocity(hull_id)
    local gx, gy, gz = scene.get_carried_velocity(body_id, px, py, pz)
    local rx, ry, rz = sub(px, py, pz, cx, cy, cz)
    return rx, ry, rz, vx - gx, vy - gy, vz - gz
end

-- 1: take off ---------------------------------------------------------------------------------------------------------

local function launch_tick()
    local rx, ry, rz, gvx, gvy, gvz = relative_to(planet_id)
    local ux, uy, uz = unit(rx, ry, rz)
    if state == "place" then
        local gx, gy, gz, nx, ny, nz = scene.get_planet_ground(planet_id, 0, 0, 1.0e7)
        local x, y, z = gx + nx * 1.2, gy + ny * 1.2, gz + nz * 1.2
        place(x, y, z, math.pi / 2, scene.get_carried_velocity(planet_id, x, y, z))
        state, phase_ticks = "settle", 0
    elseif state == "settle" then
        push(ux, uy, uz, 0)
        if phase_ticks == 120 then
            gamestate.set("launch_rest_speed", len(gvx, gvy, gvz))
            gamestate.set("launch_rest_altitude", scene.get_planet_altitude(planet_id, hull_id))
            state, phase_ticks = "ascent", 0
        end
    elseif state == "ascent" then
        -- Straight up, then over toward the east as the air thins.
        local altitude = scene.get_planet_altitude(planet_id, hull_id)
        local ex, ey, ez = unit(cross(0, 1, 0, ux, uy, uz))
        local pitch = math.rad(70) * math.min(math.max((altitude - 500) / 70000, 0), 1)
        local dx, dy, dz = unit(ux * math.cos(pitch) + ex * math.sin(pitch), uy * math.cos(pitch) + ey * math.sin(pitch),
            uz * math.cos(pitch) + ez * math.sin(pitch))
        push(dx, dy, dz, THRUST)
        local orbit = physics.get_orbit(hull_id)
        if orbit ~= nil and orbit.apoapsis >= 690000 then
            time.set_scale(50)
            state = "coast"
        end
    elseif state == "coast" then
        -- Up to the top of the arc, over the air, where a push along the way rounds the orbit.
        local vx, vy, vz = physics.get_velocity(hull_id)
        local orbit = physics.get_orbit(hull_id)
        if dot(vx, vy, vz, ux, uy, uz) <= 0 or len(rx, ry, rz) >= orbit.apoapsis - 500 then
            time.set_scale(1)
            state = "circularise"
        end
    elseif state == "circularise" then
        local vx, vy, vz = physics.get_velocity(hull_id)
        local dx, dy, dz = unit(vx, vy, vz)
        push(dx, dy, dz, THRUST)
        local orbit = physics.get_orbit(hull_id)
        if orbit ~= nil and orbit.periapsis >= 660000 then
            gamestate.set("launch_periapsis", orbit.periapsis)
            gamestate.set("launch_apoapsis", orbit.apoapsis)
            gamestate.set("launch_parts", assembled())
            gamestate.set("launch_orbit", 1)
            state = "done"
        end
    end
end

-- 2: land on the moon -------------------------------------------------------------------------------------------------

local function moon_tick()
    if state == "place" then
        -- Over the pole of the moon, 5 km over its relief, on a circular orbit along +X.
        local mx, my, mz = transform.get_world_position(moon_id)
        local radius = 205000
        local x, y, z = mx, my + radius, mz
        local vx, vy, vz = scene.get_carried_velocity(moon_id, x, y, z)
        place(x, y, z, 0, vx + math.sqrt(MOON_MU / radius), vy, vz)
        state, phase_ticks = "descent", 0
        return
    end
    local rx, ry, rz, vx, vy, vz = relative_to(moon_id)
    local distance = len(rx, ry, rz)
    local ux, uy, uz = rx / distance, ry / distance, rz / distance
    local altitude = scene.get_planet_altitude(moon_id, hull_id)
    if state == "descent" then
        -- Kill the speed over the ground, then come down slower and slower to touch it at a walk.
        local vertical = dot(vx, vy, vz, ux, uy, uz)
        local target = -math.min(math.max(0.12 * (altitude - 1), 1.2), 80)
        local hx, hy, hz = vx - ux * vertical, vy - uy * vertical, vz - uz * vertical
        local g = MOON_MU / (distance * distance)
        local ax = -0.5 * hx + ux * (0.8 * (target - vertical) + g)
        local ay = -0.5 * hy + uy * (0.8 * (target - vertical) + g)
        local az = -0.5 * hz + uz * (0.8 * (target - vertical) + g)
        local acceleration = math.min(len(ax, ay, az), THRUST)
        local dx, dy, dz = unit(ax, ay, az)
        -- The hull stays upright: the thrust leans, the hull does not.
        push(ux, uy, uz, 0)
        local force = physics.get_mass(hull_id) * acceleration
        physics.add_force(hull_id, dx * force, dy * force, dz * force)
        if altitude < 1.6 and len(vx, vy, vz) < 2 then
            state, phase_ticks = "landed", 0
        end
    elseif state == "landed" then
        -- Engines off: the vehicle settles on its hull.
        if phase_ticks == 300 then
            gamestate.set("moon_speed", len(vx, vy, vz))
            gamestate.set("moon_altitude", altitude)
            gamestate.set("moon_parts", assembled())
            gamestate.set("moon_landed", 1)
            state = "done"
        end
    end
end

-- 3: save, reload, leave ----------------------------------------------------------------------------------------------

local function save_tick(dt)
    if state == "place" then
        local cx, cy, cz = transform.get_world_position(planet_id)
        local radius = 700000
        place(cx, cy, cz + radius, 0, math.sqrt(PLANET_MU / radius), 0, 0)
        state, phase_ticks = "orbit", 0
    elseif state == "orbit" then
        if phase_ticks == 30 then
            time.set_scale(1000)
        elseif phase_ticks == 60 then
            time.set_scale(1)
        elseif phase_ticks == 90 then
            -- The slot is written at the end of the frame, after the physics step of this tick.
            local x, y, z = transform.get_world_position(hull_id)
            local vx, vy, vz = physics.get_velocity(hull_id)
            gamestate.set("saved_x", x + vx * dt)
            gamestate.set("saved_y", y + vy * dt)
            gamestate.set("saved_z", z + vz * dt)
            gamestate.set("saved_mass", physics.get_mass(hull_id))
            gamestate.set("saved_axis", physics.get_orbit(hull_id).semi_major_axis)
            gamestate.set("save_done", 1)
            save.save_game(1)
        elseif phase_ticks == 150 then
            save.load_game(1)
        end
    end
end

-- After the load: the vehicle is where it was saved, whole, and its engines take it to a higher orbit.
local function reload_tick()
    if state == "reloaded" then
        hull_id = scene.find_entity("Hull")
        parts = scene.find_entities("Part")
        local x, y, z = transform.get_world_position(hull_id)
        gamestate.set("reload_position_error", len(x - gamestate.get("saved_x"), y - gamestate.get("saved_y"),
            z - gamestate.get("saved_z")))
        gamestate.set("reload_mass_error", math.abs(physics.get_mass(hull_id) - gamestate.get("saved_mass")))
        gamestate.set("reload_parts", assembled())
        state, phase_ticks = "leave", 0
    elseif state == "leave" then
        local vx, vy, vz = physics.get_velocity(hull_id)
        local dx, dy, dz = unit(vx, vy, vz)
        push(dx, dy, dz, THRUST)
        if phase_ticks == 120 then
            local raised = physics.get_orbit(hull_id).semi_major_axis - gamestate.get("saved_axis")
            gamestate.set("reload_raised", raised)
            state = "done"
        end
    end
end

-- 4: write the vehicle as a prefab, fly the copy ----------------------------------------------------------------------

local function prefab_tick()
    if state == "place" then
        gamestate.set("build_parts", assembled())
        gamestate.set("build_mass", physics.get_mass(hull_id))
        local path = save.write_prefab(hull_id, "built_vehicle")
        scene.destroy_entity(hull_id)
        gamestate.set("build_written", path ~= nil and path ~= "" and 1 or 0)
        state, phase_ticks = "respawn", 0
        gamestate.set("build_path", path or "")
    elseif state == "respawn" and phase_ticks == 2 then
        hull_id = scene.spawn_prefab(gamestate.get("build_path"), 0, 0, 80000)
        state, phase_ticks = "count", 0
    elseif state == "count" and phase_ticks == 2 then
        -- The copy has its body from the tick after it was spawned.
        parts = scene.find_entities("Part")
        gamestate.set("copy_parts", assembled())
        gamestate.set("copy_mass", physics.get_mass(hull_id))
        state, phase_ticks = "fly", 0
    elseif state == "fly" then
        push(0, 0, 1, THRUST)
        if phase_ticks == 180 then
            local vx, vy, vz = physics.get_velocity(hull_id)
            gamestate.set("copy_speed", len(vx, vy, vz))
            gamestate.set("copy_parts_after", assembled())
            state = "done"
        end
    end
end

-- Hooks ---------------------------------------------------------------------------------------------------------------

function on_create()
    planet_id = scene.find_entity("Homeworld")
    moon_id = scene.find_entity("Moon")
    camera_id = scene.find_entity("Camera")
    if gamestate.get("save_done", 0) == 1 then
        mode, state = 3, "reloaded"
    end
end

local function pick()
    for key = 1, 4 do
        if input.is_key_pressed(48 + key) then
            return key
        end
    end
    return 0
end

-- The camera rides with the vehicle: the floating origin follows it, and the vehicle keeps its precision far out.
local function follow()
    if hull_id ~= 0 and state ~= "pick" then
        local x, y, z = transform.get_world_position(hull_id)
        transform.set_world_position(camera_id, x, y, z + 30)
    end
end

function on_tick(dt)
    follow()
    ticks = ticks + 1
    phase_ticks = phase_ticks + 1
    gamestate.set("vehicle_state", state)
    if state == "pick" then
        mode = pick()
        if mode ~= 0 then
            gamestate.set("mode", mode)
            spawn_vehicle()
            state = "merge"
        end
        return
    elseif state == "merge" then
        merge_parts()
        state, phase_ticks = "place", 0
        return
    end
    if mode == 1 then
        launch_tick()
    elseif mode == 2 then
        moon_tick()
    elseif mode == 3 and gamestate.get("save_done", 0) == 1 and state ~= "orbit" then
        reload_tick()
    elseif mode == 3 then
        save_tick(dt)
    elseif mode == 4 then
        prefab_tick()
    end
end
