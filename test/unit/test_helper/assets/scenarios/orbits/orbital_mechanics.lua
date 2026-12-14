-- Acceptance of the orbital mechanics at the scale of a planet: a craft on a low circular orbit of a planet of
-- 600 km, a probe around a moon that orbits the planet 12 000 km away. Tick 2 launches both, tick 4 records the
-- orbits; from tick 20 the time warps 100 000 times for 120 ticks (about ten orbits of the craft), then runs at 1.

local homeworld_id, satellite_id, craft_id, probe_id = 0, 0, 0, 0
local ticks = 0
local craft_axis = 0
local probe_radius = 300000

local function circular_speed(mu, radius)
    return math.sqrt(mu / radius)
end

function on_create()
    homeworld_id = scene.find_entity("Homeworld")
    satellite_id = scene.find_entity("Satellite")
    craft_id = scene.find_entity("Craft")
    probe_id = scene.find_entity("Probe")
end

local function launch()
    local planet_mu = 9.81 * 600000 * 600000
    physics.set_velocity(craft_id, 0, 0, -circular_speed(planet_mu, 700000))
    -- The moon turns counter-clockwise seen from +Y: at mean anomaly m it moves along (-sin m, 0, -cos m).
    local moon = physics.get_orbit(satellite_id)
    local m = math.rad(moon.mean_anomaly)
    local moon_speed = moon.speed
    local mx, my, mz = transform.get_world_position(satellite_id)
    local moon_mu = 1.63 * 200000 * 200000
    local orbit_speed = circular_speed(moon_mu, probe_radius)
    -- The probe stands above the moon's pole and goes round it along +X.
    transform.set_world_position(probe_id, mx, my + probe_radius, mz)
    physics.set_velocity(probe_id, -moon_speed * math.sin(m) + orbit_speed, 0, -moon_speed * math.cos(m))
end

local function distance(a, b)
    local ax, ay, az = transform.get_world_position(a)
    local bx, by, bz = transform.get_world_position(b)
    return math.sqrt((ax - bx) ^ 2 + (ay - by) ^ 2 + (az - bz) ^ 2)
end

function on_tick(dt)
    ticks = ticks + 1
    if ticks == 2 then
        launch()
    elseif ticks == 20 then
        time.set_scale(100000)
    elseif ticks == 140 then
        time.set_scale(1)
    end
    if ticks < 4 then
        return
    end
    local craft = physics.get_orbit(craft_id)
    local probe = physics.get_orbit(probe_id)
    if ticks == 4 then
        craft_axis = craft.semi_major_axis
    end
    gamestate.set("orbit_ticks", ticks)
    gamestate.set("orbit_rails", physics.is_on_rails() and 1 or 0)
    gamestate.set("craft_on_planet", craft.source == homeworld_id and 1 or 0)
    gamestate.set("craft_axis_drift", math.abs(craft.semi_major_axis - craft_axis))
    gamestate.set("craft_eccentricity", craft.eccentricity)
    gamestate.set("craft_radius_error", math.abs(distance(craft_id, homeworld_id) - 700000))
    gamestate.set("probe_on_moon", probe.source == satellite_id and 1 or 0)
    gamestate.set("probe_radius_error", math.abs(distance(probe_id, satellite_id) - probe_radius))
end
