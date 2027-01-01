-- Far orbit scene script, opened by the telescope of the observatory of the hub: a station, a moon and a relay one
-- astronomical unit from the world's zero, where a float steps by 16 km. The scene's floating origin keeps the camera
-- near zero: every root entity carries a `WorldPosition` in double, so the ruler beads by the debris, 20 cm apart, stay
-- distinct. The camera is the cockpit of a ship (`ShipController`: mouse to steer, A / D to roll, W / S to thrust, Z
-- for the flight assist), its dashboard on the HUD. The objective: dock with the debris drifting past the station (fly
-- within `dock_distance` of it, its `HudMarker` shows the way), which marks the place done and goes back to the hub. J
-- jumps between the station and the relay, 400 000 km apart; Escape (or Start) goes back to the hub without completing
-- it. The planet Cinder hangs below the station (a planet layer, drawn in scaled space from the relay), and debris
-- fields stream in as world partition cells along the way. The moon pulls three moonlets (a `GravitySource`, the
-- scene's world gravity is zero): launched on circular orbits at the first update, they follow them in the solver.
-- Period and comma raise and lower the time warp (1, 10, 100, 1000): above the scene's rails time scale the moonlets go
-- on rails, their conic arcs computed in closed form. At the relay their `SimulationLod` demotes them: they keep
-- orbiting on a coarse tick and are back in the solver on the return. L flies the ship over a landing site of Cinder
-- and drops three probes there: Cinder's `GravitySource` pulls them down, its terrain collision stops them on the
-- relief, and a physics ray cast down by the site meets the ground. Cinder turns on itself every five minutes (`Spin`,
-- about an axis 14 degrees off the vertical, a short day so the turn shows): the probes start with the ground under
-- them and rest on it as it turns, under the time warp too, and its `Atmosphere` holds air at the site. P drops them
-- on the tip of Pebble instead, a small body shaped by three spheres joined smoothly (a `Planet` with a free-form
-- base shape and airless ground layers): its point gravity, at its centre of mass, pulls them onto its far end.
-- A satellite circles Cinder on an `Orbit` (elements in the scene); O swings it half a turn on, to the far side of the
-- same orbit (physics.set_orbit, the elements read back by physics.get_orbit). U draws the spiral the first moonlet would
-- climb under a small thrust along its velocity, predicted on a worker and drawn when it is ready. M opens the map: the cockpit
-- stops steering and the camera stands high over Cinder, whose marker, the satellite's and the satellite's orbit
-- drawn as a `Polyline` show, the lens flare of the sun dimmed; M again puts the camera back where it was. N switches the multisampling of the graphics
-- quality between 1 and 4 samples, smoothing the horizon of Cinder and the edges of the station; H switches the
-- temporal anti-aliasing, which smooths them over the frames instead. K keeps the far
-- shadow cascades of the sun for 8 frames (`shadow_cache_frames`), the HUD counting the cascades drawn and reused.
-- B lets a planet under 64 pixels on every view give back its maps after three seconds (`far_body_pixels`): from the
-- relay, Cinder and Pebble keep a small relief map and their level-0 chunks, and load the rest back on the return. When the mooring of
-- the salvage tug snaps, the scene script hears it too (`on_joint_break(a, b)`, `a` the entity of the joint). The sun
-- is a `Star` one astronomical unit away, lighting each body from where it stands for it, and a red dwarf companion
-- adds a second colour to the sky of Cinder. V shows the relay camera on the HUD: 400 000 km from the floating origin,
-- its view is drawn relative to its own eye, so the relay and its moon keep their shapes. A supply tender circles Cinder
-- without an entity, an orbit on rails with a battery: the sun charges it, the shadow of Cinder drains it, and the script
-- only answers the events at their dates, whatever the time warp; the HUD shows the charge.
-- Demonstrates: transform.get_world_position / set_world_position (double precision), scene.get_world_origin, the
-- floating origin of a scene (`FloatingOrigin:`), the world partition (`WorldPartition:`), a `Planet`,
-- scene.get_loaded_world_cells, scene.get_planet_altitude, a distance in double, ui.set_text, entity.get_ship_speed,
-- entity.get_ship_throttle, entity.is_ship_assist_on, ui.set_progress, ui.set_visible, physics.get_gravity,
-- physics.set_velocity, physics.is_on_rails, time.set_scale, entity.is_demoted, scene.get_planet_ground,
-- physics.set_transform, physics.raycast_3d, scene.get_carried_velocity, physics.get_atmosphere (and its air profile),
-- physics.get_orbit_path, physics.get_orbit, physics.set_orbit, entity.set_hud_marker_enabled,
-- physics.request_trajectory, physics.poll_trajectory, physics.get_rails_time (a path under thrust),
-- physics.set_rails_orbit, physics.set_rails_resource, physics.set_rails_resource_rate, physics.get_rails_resource,
-- physics.watch_rails_shadow, physics.take_rails_event (a battery in and out of a shadow, on rails),
-- entity.set_ship_enabled, polyline.set_points, planetmap.request (the map picture), entity.set_render_target_enabled, entity.set_material_param, a `Star`,
-- settings.get_quality, settings.set_quality, on_joint_break in a scene script, sound.set_pitch (the engine follows the
-- throttle), sound.set_filter (muffled on the map), sound.set_position (the beacon of the debris, with its Doppler),
-- entity.get_field / set_field on the post process of a `Camera` (the flare dimmed on the map), entity.set_camera_enabled
-- (G: the relay view full screen, the cockpit camera off), a ring on its own clock (`DebrisField` `time`), an outpost
-- on the turning ground of Cinder drawn and placed in double, a colour written as a list, time.now (script cost),
-- scene.read_planet_ground (many heights in one call), physics.read_lines_of_sight (a body between two points),
-- scene.get_shadow_stats (the shadow cascades kept from frame to frame), scene.get_residency (the far bodies).

properties = {
    { name = "hub_scene", type = "string", default = "scenes/world_map.owl" },
    { name = "camera", type = "string", default = "OrbitCamera" },
    { name = "relay_offset", type = "float", default = 400000000.0 },  -- metres from the station to the relay, along x
    { name = "planet", type = "string", default = "Cinder" },
    { name = "pebble", type = "string", default = "Pebble" },
    { name = "satellite", type = "string", default = "Satellite" },
    { name = "map_height", type = "float", default = 120000.0 },   -- metres over Cinder of the map camera
    { name = "ring_rate", type = "float", default = 20.0 },        -- seconds of the ring clock per second of play
    { name = "map_distance", type = "float", default = 200000.0 }, -- metres back from Cinder, along +Z
    { name = "debris", type = "string", default = "Debris" },
    { name = "dock_distance", type = "float", default = 6.0, min = 0.5 },
    { name = "docked_delay", type = "float", default = 1.5, min = 0 },
    { name = "moon", type = "string", default = "Moon" },
    { name = "moonlet_count", type = "int", default = 3, min = 0 },
    { name = "burn_acceleration", type = "float", default = 0.006, min = 0 },  -- m/s2, along the velocity of the moonlet
    { name = "burn_seconds", type = "float", default = 250.0, min = 1 },
    { name = "probe_count", type = "int", default = 3, min = 0 },
    -- Direction of the landing site from the centre of the planet.
    { name = "site_x", type = "float", default = 0.0 },
    { name = "site_y", type = "float", default = 1.0 },
    { name = "site_z", type = "float", default = 0.0 },
}

local warp_levels = { 1, 10, 100, 1000 }
local warp_index = 1
local warp_id = 0
local moon_id = 0
local moonlets = {}
local moonlet_radii = {}
local launched = false
local probes = {}
local site = nil
local satellite_id = 0
local beacon_phase = 0
local satellite_path_id = 0
local burn_path_id = 0
local burn_request = nil
local burn_path = {}
local map_on = false
local cockpit_flare = nil
local relay_camera_id = 0
local relay_view_id = 0
local map_picture_id = 0
local map_image_id = 0
local map_requested = false
local relay_view_on = false
local relay_full_id = 0
local relay_full_on = false
local ring_id = 0
local ring_clock = 0.0
local outpost_id = 0
local outpost_radius = nil
local outpost_drift = 0.0
local cockpit_view = nil
local map_coords = {}

local readout_id = 0
local objective_id = 0
local speed_id = 0
local dock_id = 0
local throttle_id = 0
local assist_on_id = 0
local assist_off_id = 0
local assist_shown = nil
local camera_id = 0
local planet_id = 0
local cockpit_clouds = nil
local scan_overlay = nil
local pebble_id = 0
local debris_id = 0
local leaving = false
local at_relay = false
local docked_clock = -1
local engine_sound = 0
local beacon_sound = 0
local peak_pitch = 0

local TENDER = 1           -- id of the rails orbit of the tender
local TENDER_POWER = 0.5   -- percent of its battery per second, gained in the sun and lost in the dark
local tender_eclipses = 0
local tender_fills = 0
local tender_dark = false

-- A tender on a circular orbit around Cinder, its battery half full.
local function launch_tender()
    if physics.set_rails_orbit(TENDER, planet_id, 45000, 0, 0, 0, 0, 90) then
        physics.set_rails_resource(TENDER, "charge", 50, 100, TENDER_POWER)
        physics.watch_rails_shadow(TENDER, planet_id)
    end
end

-- The events of the tender since the last frame, each answered at its own date; the charge for the HUD.
local function update_tender()
    local event = physics.take_rails_event()
    while event ~= nil do
        if event.type == "enter_shadow" then
            tender_dark = true
            tender_eclipses = tender_eclipses + 1
            physics.set_rails_resource_rate(TENDER, "charge", -TENDER_POWER, event.time)
        elseif event.type == "leave_shadow" then
            tender_dark = false
            physics.set_rails_resource_rate(TENDER, "charge", TENDER_POWER, event.time)
        elseif event.type == "full" then
            tender_fills = tender_fills + 1
        end
        event = physics.take_rails_event()
    end
    local charge = physics.get_rails_resource(TENDER, "charge") or 0
    gamestate.set("orbit_tender_charge", charge)
    gamestate.set("orbit_tender_eclipses", tender_eclipses)
    gamestate.set("orbit_tender_fills", tender_fills)
    return charge
end

function on_create()
    readout_id = ui.find("WorldReadout")
    objective_id = ui.find("ObjectiveText")
    speed_id = ui.find("SpeedText")
    dock_id = ui.find("DockText")
    throttle_id = ui.find("ThrottleBar")
    assist_on_id = ui.find("AssistOn")
    assist_off_id = ui.find("AssistOff")
    camera_id = scene.find_entity(camera)
    planet_id = scene.find_entity(planet)
    pebble_id = scene.find_entity(pebble)
    satellite_id = scene.find_entity(satellite)
    satellite_path_id = scene.find_entity("SatellitePath")
    burn_path_id = scene.find_entity("BurnPath")
    relay_camera_id = scene.find_entity("RelayCamera")
    relay_view_id = ui.find("RelayView")
    map_picture_id = ui.find("MapPicture")
    map_image_id = ui.find("MapPictureImage")
    relay_full_id = ui.find("RelayFull")
    ring_id = scene.find_entity("RubbleRing")
    outpost_id = scene.find_entity("Outpost")
    debris_id = scene.find_entity(debris)
    warp_id = ui.find("WarpText")
    moon_id = scene.find_entity(moon)
    launch_tender()
    for index = 0, moonlet_count - 1 do
        local id = scene.find_entity("Moonlet" .. index)
        if id ~= 0 then
            moonlets[#moonlets + 1] = id
        end
    end
    for index = 0, probe_count - 1 do
        local id = scene.find_entity("Probe" .. index)
        if id ~= 0 then
            probes[#probes + 1] = id
        end
    end
    engine_sound = sound.play("sounds/orbit/engine.owlsound")
    beacon_sound = sound.play("sounds/orbit/beacon.owlsound")
    gamestate.set("orbit_engine_pitch", 1)
    gamestate.set("orbit_docked", 0)
    gamestate.set("orbit_scene_joint_break", 0)
    gamestate.set("orbit_landing", 0)
    gamestate.set("orbit_pebble_landing", 0)
    ui.transition_fade_in(0.4)
end

local function leave()
    leaving = true
    sound.stop(engine_sound)
    sound.stop(beacon_sound)
    scene.transition_to(hub_scene, "fade_out", 0.4)
end

-- The ship's engine rises in pitch with the throttle and is muffled on the map; the beacon of the debris is heard from
-- where the debris is, with the Doppler of the ship's approach.
local function update_sound(throttle)
    local pitch = 0.6 + 1.4 * throttle
    sound.set_pitch(engine_sound, pitch)
    sound.set_filter(engine_sound, 1, 1, map_on and 0.15 or 1)
    gamestate.set("orbit_engine_pitch", pitch)
    peak_pitch = math.max(peak_pitch, pitch)
    gamestate.set("orbit_engine_pitch_peak", peak_pitch)
    if debris_id ~= 0 then
        local dx, dy, dz = transform.get_position(debris_id)
        sound.set_position(beacon_sound, dx, dy, dz)
    end
    -- The satellite's beacon light pulses: its emission set for this entity only, not in its material.
    if satellite_id ~= 0 then
        beacon_phase = (beacon_phase + time.delta()) % 2
        local glow = beacon_phase < 0.3 and 20000 or 0
        entity.set_material_param(satellite_id, -1, "emissive", { 1, 0.25, 0.1 })
        entity.set_material_param(satellite_id, -1, "emissiveLuminance", glow)
        gamestate.set("orbit_beacon_glow", math.max(gamestate.get("orbit_beacon_glow") or 0, glow))
    end
end

-- Distance from the camera to the debris, in metres, from the double world positions.
local function debris_distance(x, y, z)
    if debris_id == 0 then
        return math.huge
    end
    local dx, dy, dz = transform.get_world_position(debris_id)
    return math.sqrt((dx - x) ^ 2 + (dy - y) ^ 2 + (dz - z) ^ 2)
end

-- The dashboard: speed, throttle, flight assist and the distance to the debris.
local function update_dashboard(distance)
    ui.set_text(speed_id, string.format("%.0f m/s", entity.get_ship_speed(camera_id) or 0))
    local throttle = math.abs(entity.get_ship_throttle(camera_id) or 0)
    ui.set_progress(throttle_id, throttle)
    update_sound(throttle)
    local assist = entity.is_ship_assist_on(camera_id) ~= false
    if assist ~= assist_shown then
        assist_shown = assist
        ui.set_visible(assist_on_id, assist)
        ui.set_visible(assist_off_id, not assist)
    end
    if distance < 10000 then
        ui.set_text(dock_id, string.format("DOCK %.0f m", distance))
    else
        ui.set_text(dock_id, string.format("DOCK %.0f km", distance / 1000))
    end
end

-- Offset of a moonlet from the moon, in metres.
local function moon_offset(id)
    local mx, my, mz = transform.get_world_position(moon_id)
    local x, y, z = transform.get_world_position(id)
    return x - mx, y - my, z - mz
end

-- Each moonlet on a circular orbit around the moon's Y axis, at the speed its pull asks: v = sqrt(g r).
local function launch_moonlets()
    launched = true
    if moon_id == 0 then
        return
    end
    for index, id in ipairs(moonlets) do
        local rx, ry, rz = moon_offset(id)
        local r = math.sqrt(rx * rx + ry * ry + rz * rz)
        -- The physics works around the floating origin: the local position of the root entity.
        local gx, gy, gz = physics.get_gravity(transform.get_position(id))
        local speed = math.sqrt(math.sqrt(gx * gx + gy * gy + gz * gz) * r)
        local flat = math.sqrt(rx * rx + rz * rz)
        physics.set_velocity(id, speed * rz / flat, 0, -speed * rx / flat)
        moonlet_radii[index] = r
    end
    gamestate.set("orbit_launched", 1)
end

-- Fly over a site of a body in a direction from its centre and drop the probes above it, from the ground point and
-- normal of the body there.
local function land_on(body_id, dx, dy, dz)
    if body_id == 0 then
        return false
    end
    local cx, cy, cz = transform.get_world_position(body_id)
    local far = 1.0e7
    local gx, gy, gz, nx, ny, nz = scene.get_planet_ground(body_id, cx + dx * far, cy + dy * far, cz + dz * far)
    if gx == nil then
        return false
    end
    site = { x = gx, y = gy, z = gz, nx = nx, ny = ny, nz = nz, body = body_id }
    transform.set_world_position(camera_id, gx + nx * 25, gy + ny * 25, gz + nz * 25 + 40)
    transform.set_rotation(camera_id, -0.56, 0, 0)
    local ox, oy, oz = scene.get_world_origin()
    for index, id in ipairs(probes) do
        local up = 4 + 2 * index
        local side = (index - 2) * 2.5
        local px, py, pz = gx + nx * up + side, gy + ny * up, gz + nz * up
        physics.set_transform(id, px - ox, py - oy, pz - oz, 0.4 * index, 0.7, 0)
        -- Cinder turns: a probe starts with the ground under it.
        physics.set_velocity(id, scene.get_carried_velocity(body_id, px, py, pz))
    end
    return true
end

-- An outpost set beside the landing site, then carried by Cinder: its distance to the centre holds to the millimetre.
local function place_outpost(gx, gy, gz, nx, ny, nz)
    if outpost_id == 0 or outpost_radius ~= nil then
        return
    end
    transform.set_world_position(outpost_id, gx + nx * 1.5 - 12, gy + ny * 1.5, gz + nz * 1.5)
    entity.set_parent(outpost_id, planet_id)
    entity.set_visible(outpost_id, true)
    local tinted = entity.set_field(outpost_id, "MeshRenderer", "color", { 0.95, 0.8, 0.55, 1 })
    gamestate.set("orbit_outpost_tinted", tinted and 1 or 0)
    outpost_radius = -1
end

local function update_outpost()
    if outpost_radius == nil then
        return
    end
    local cx, cy, cz = transform.get_world_position(planet_id)
    local x, y, z = transform.get_world_position(outpost_id)
    local radius = math.sqrt((x - cx) ^ 2 + (y - cy) ^ 2 + (z - cz) ^ 2)
    if outpost_radius < 0 then
        outpost_radius = radius
    end
    outpost_drift = math.max(outpost_drift, math.abs(radius - outpost_radius))
    gamestate.set("orbit_outpost_drift", outpost_drift)
end

local function land()
    if land_on(planet_id, site_x, site_y, site_z) then
        gamestate.set("orbit_landing", 1)
        gamestate.set("orbit_impostor_distance", entity.get_field(planet_id, "Planet", "scatter.1.impostorDistance") or 0)
        gamestate.set("orbit_ground_cover", entity.get_field(planet_id, "Planet", "scatter.1.groundCover") or 0)
        place_outpost(site.x, site.y, site.z, site.nx, site.ny, site.nz)
    end
end

-- The rocks a craft could hit around the landing site on Pebble, asked for at every tick: the pebbles are left out.
local on_pebble = false

local function update_rocks()
    local rocks = scene.get_planet_objects(pebble_id, site.x, site.y, site.z, 80, { solid = true })
    local pebbles = scene.get_planet_objects(pebble_id, site.x, site.y, site.z, 5, { rules = { 2 } })
    gamestate.set("orbit_solid_rocks", #rocks)
    gamestate.set("orbit_pebbles", #pebbles)
end

-- The tip of Pebble: the far end of its largest sphere, along the X axis of the body; its ground there is much farther
-- from the centre than on its side.
local function land_on_pebble()
    if pebble_id == 0 then
        return
    end
    local cx, cy, cz = transform.get_world_position(pebble_id)
    local far = 1.0e6
    local tx, ty, tz = scene.get_planet_ground(pebble_id, cx - far, cy, cz)
    local sx, sy, sz = scene.get_planet_ground(pebble_id, cx, cy + far, cz)
    if tx ~= nil and sx ~= nil then
        local tip = math.sqrt((tx - cx) ^ 2 + (ty - cy) ^ 2 + (tz - cz) ^ 2)
        local side = math.sqrt((sx - cx) ^ 2 + (sy - cy) ^ 2 + (sz - cz) ^ 2)
        gamestate.set("orbit_pebble_elongation", tip / side)
    end
    -- Pebble has no sea: its craters keep their relief below its sea level, read as negative heights.
    local xs, ys, zs = {}, {}, {}
    for step = 1, 256 do
        local polar = math.acos(1 - 2 * (step - 0.5) / 256)
        local around = (step - 1) * 2.399963
        xs[step] = cx + math.sin(polar) * math.cos(around) * far
        ys[step] = cy + math.cos(polar) * far
        zs[step] = cz + math.sin(polar) * math.sin(around) * far
    end
    local lowest = math.huge
    for _, height in ipairs(scene.read_planet_ground(pebble_id, xs, ys, zs, nil, false).height) do
        lowest = math.min(lowest, height)
    end
    gamestate.set("orbit_pebble_lowest", lowest)
    if land_on(pebble_id, -1, 0, 0) then
        gamestate.set("orbit_pebble_landing", 1)
        on_pebble = true
    end
end

-- The probes resting on the turning ground, the air at the site, and a ray cast down by the site meeting the planet.
local function update_landing()
    local resting = 0
    local body_id = site.body
    for _, id in ipairs(probes) do
        local altitude = scene.get_planet_altitude(body_id, id)
        local px, py, pz = transform.get_world_position(id)
        local gx, gy, gz = scene.get_carried_velocity(body_id, px, py, pz)
        local vx, vy, vz = physics.get_velocity(id)
        vx, vy, vz = vx - gx, vy - gy, vz - gz
        if altitude > -0.5 and altitude < 2.5 and math.sqrt(vx * vx + vy * vy + vz * vz) < 0.2 then
            resting = resting + 1
        end
    end
    gamestate.set("orbit_probes_resting", resting)
    -- The site turns with Cinder: the first probe rests on it, the air and the ray are read there.
    local px, py, pz = transform.get_world_position(probes[1])
    local density, _, _, temperature, sound = physics.get_atmosphere(px, py, pz)
    gamestate.set("orbit_site_air", density ~= nil and density > 0.5 and 1 or 0)
    -- The profile of Cinder's air: a cold, carbon dioxide air, its speed of sound below the one of the Earth.
    gamestate.set("orbit_site_temperature", temperature or 0)
    gamestate.set("orbit_site_sound", sound or 0)
    local cx, cy, cz = transform.get_world_position(body_id)
    local ux, uy, uz = px - cx, py - cy, pz - cz
    local length = math.sqrt(ux * ux + uy * uy + uz * uz)
    ux, uy, uz = ux / length, uy / length, uz / length
    local ox, oy, oz = scene.get_world_origin()
    local hit = physics.raycast_3d(px + ux * 60 - ox, py + uy * 60 - oy, pz + uz * 60 + 12 - oz, -ux, -uy, -uz, 200)
    gamestate.set("orbit_ground_hit", (hit ~= nil and hit.entity == body_id) and 1 or 0)
    if body_id ~= planet_id then
        return
    end
    -- The lava river rings Cinder about its pole (its spin axis) 60 m beside the site, toward +X: its bed lies below the
    -- ground on both of its banks.
    local far = 1.0e7
    local function ground_height(angle)
        local _, _, _, _, _, _, height = scene.get_planet_ground(planet_id, cx + math.sin(angle) * far,
            cy + math.cos(angle) * far, cz)
        return height or 0
    end
    local step = 60 / 30000
    local dip = (ground_height(0) + ground_height(2 * step)) / 2 - ground_height(step)
    gamestate.set("orbit_river_dip", math.floor(dip))
end

-- The relay camera on the HUD: 400 000 km from the floating origin, it draws relative to its own eye.
local function set_relay_view(on)
    relay_view_on = on
    entity.set_render_target_enabled(relay_camera_id, on)
    ui.set_visible(relay_view_id, on)
    gamestate.set("orbit_relay_view", on and 1 or 0)
    local x, y, z = transform.get_world_position(relay_camera_id)
    local ox, oy, oz = scene.get_world_origin()
    -- The relay serves the map only while no body stands between it and the station.
    local sight = physics.read_lines_of_sight({ ox }, { oy }, { oz }, { x }, { y }, { z }, { planet_id, pebble_id })
    gamestate.set("orbit_relay_sight", sight.clear[1])
    gamestate.set("orbit_relay_view_reach", math.abs(x - ox))
end

-- The relay view full screen: the cockpit camera off, so the scene under the image is not drawn.
local function set_relay_full(on)
    relay_full_on = on
    entity.set_render_target_enabled(relay_camera_id, on or relay_view_on)
    ui.set_visible(relay_full_id, on)
    entity.set_camera_enabled(camera_id, not on)
    gamestate.set("orbit_relay_full", on and 1 or 0)
    gamestate.set("orbit_cockpit_camera", entity.is_camera_enabled(camera_id) and 1 or 0)
end

-- The map: the camera high over Cinder, the markers and the satellite's orbit shown; back to the cockpit after.
local function set_map(on)
    map_on = on
    entity.set_ship_enabled(camera_id, not on)
    entity.set_hud_marker_enabled(planet_id, on)
    entity.set_hud_marker_enabled(satellite_id, on)
    gamestate.set("orbit_map", on and 1 or 0)
    ui.set_visible(map_picture_id, on)
    -- The relief of Cinder in the colours of an atlas, baked once on the workers, the frames going on meanwhile.
    if on and not map_requested then
        local picture = planetmap.request(planet_id, "orbit_cinder_map", {
            type = "heights",
            width = 512,
            stretch = true,
            palette = { { 0.16, 0.2, 0.17 }, { 0.42, 0.4, 0.27 }, { 0.62, 0.44, 0.3 }, { 0.95, 0.93, 0.88 } },
            sea = { 0.05, 0.13, 0.22 },
        })
        map_requested = picture ~= nil and ui.set_image(map_image_id, picture)
        gamestate.set("orbit_map_shown", map_requested and 1 or 0)
    end
    cockpit_flare = cockpit_flare or entity.get_field(camera_id, "Camera", "lensFlareIntensity")
    if cockpit_flare ~= nil then
        entity.set_field(camera_id, "Camera", "lensFlareIntensity", on and cockpit_flare * 0.25 or cockpit_flare)
        gamestate.set("orbit_flare", entity.get_field(camera_id, "Camera", "lensFlareIntensity"))
    end
    -- A scan grid laid over Cinder on the map: a runtime texture as the overlay of the planet.
    if on then
        local pixels = {}
        for row = 1, 32 do
            for column = 1, 64 do
                local line = row % 8 == 0 or column % 8 == 0
                for _, value in ipairs({ 80, 255, 140, line and 220 or 0 }) do
                    pixels[#pixels + 1] = value
                end
            end
        end
        scan_overlay = texture.create("orbit_scan", 64, 32, pixels)
    end
    entity.set_field(planet_id, "Planet", "overlay", on and scan_overlay or "")
    gamestate.set("orbit_overlay", (entity.get_field(planet_id, "Planet", "overlay") or "") ~= "" and 1 or 0)
    -- The clouds of Cinder thinned on the map, by the path of a field of a list.
    cockpit_clouds = cockpit_clouds or entity.get_field(planet_id, "Planet", "shells.1.opacity")
    if cockpit_clouds ~= nil then
        entity.set_field(planet_id, "Planet", "shells.1.opacity", on and cockpit_clouds * 0.3 or cockpit_clouds)
        gamestate.set("orbit_clouds", entity.get_field(planet_id, "Planet", "shells.1.opacity"))
    end
    if on then
        local x, y, z = transform.get_world_position(camera_id)
        local rx, ry, rz = transform.get_rotation(camera_id)
        cockpit_view = { x = x, y = y, z = z, rx = rx, ry = ry, rz = rz }
        local cx, cy, cz = transform.get_world_position(planet_id)
        transform.set_world_position(camera_id, cx, cy + map_height, cz + map_distance)
        transform.set_rotation(camera_id, -math.atan(map_height / map_distance), 0, 0)
        return
    end
    polyline.set_points(satellite_path_id, {})
    if cockpit_view ~= nil then
        transform.set_world_position(camera_id, cockpit_view.x, cockpit_view.y, cockpit_view.z)
        transform.set_rotation(camera_id, cockpit_view.rx, cockpit_view.ry, cockpit_view.rz)
        local x, y, z = transform.get_world_position(camera_id)
        gamestate.set("orbit_cockpit_error", math.sqrt((x - cockpit_view.x) ^ 2 + (y - cockpit_view.y) ^ 2
            + (z - cockpit_view.z) ^ 2))
    end
end

-- In the map, the satellite's orbit from where it is; its distance to Cinder and the camera's for the scenario.
local function update_map()
    local path = physics.get_orbit_path(satellite_id, 128)
    for index, point in ipairs(path) do
        map_coords[index * 3 - 2] = point.x
        map_coords[index * 3 - 1] = point.y
        map_coords[index * 3] = point.z
    end
    polyline.set_points(satellite_path_id, map_coords)
    gamestate.set("orbit_map_picture", planetmap.is_ready("orbit_cinder_map") and 1 or 0)
    local cx, cy, cz = transform.get_world_position(planet_id)
    local sx, sy, sz = transform.get_world_position(satellite_id)
    local x, y, z = transform.get_world_position(camera_id)
    gamestate.set("orbit_map_points", #path)
    gamestate.set("orbit_satellite_distance", math.sqrt((sx - cx) ^ 2 + (sy - cy) ^ 2 + (sz - cz) ^ 2))
    gamestate.set("orbit_map_distance", math.sqrt((x - cx) ^ 2 + (y - cy) ^ 2 + (z - cz) ^ 2))
end

-- The satellite put on the far side of its orbit, the same elements half a turn on.
local function swing_satellite()
    local orbit = physics.get_orbit(satellite_id)
    if orbit == nil then
        return
    end
    physics.set_orbit(satellite_id, planet_id, orbit.semi_major_axis, orbit.eccentricity, orbit.inclination,
        orbit.ascending_node, orbit.periapsis_argument, (orbit.mean_anomaly + 180) % 360)
end

-- The path of the first moonlet with an engine pushing it along its velocity, asked from a worker.
local function request_burn()
    if burn_request ~= nil or moonlets[1] == nil or burn_path_id == 0 then
        return
    end
    local now = physics.get_rails_time()
    burn_request = physics.request_trajectory(moonlets[1], {
        duration = burn_seconds,
        samples = 256,
        thrusts = { { start = now, stop = now + burn_seconds, acceleration = burn_acceleration } },
    })
end

-- Draws the predicted path once it is ready; how far it climbs from the moon for the scenario.
local function update_burn()
    if burn_request == nil then
        return
    end
    local status, path = physics.poll_trajectory(burn_request, burn_path)
    if status == "pending" then
        return
    end
    burn_request = nil
    if path == nil then
        return
    end
    local coords = {}
    for index = 1, path.count do
        coords[index * 3 - 2] = path.x[index]
        coords[index * 3 - 1] = path.y[index]
        coords[index * 3] = path.z[index]
    end
    polyline.set_points(burn_path_id, coords)
    local mx, my, mz = transform.get_world_position(moon_id)
    local function radius(index)
        return math.sqrt((path.x[index] - mx) ^ 2 + (path.y[index] - my) ^ 2 + (path.z[index] - mz) ^ 2)
    end
    gamestate.set("orbit_burn_points", path.count)
    gamestate.set("orbit_burn_climb", radius(path.count) / radius(1))
end

-- The time warp and the moonlets: warp level, rails, demoted count and how far the orbits drifted.
local function update_warp()
    if input.is_action_just_pressed("orbit_warp_up") and warp_index < #warp_levels then
        warp_index = warp_index + 1
        time.set_scale(warp_levels[warp_index])
    elseif input.is_action_just_pressed("orbit_warp_down") and warp_index > 1 then
        warp_index = warp_index - 1
        time.set_scale(warp_levels[warp_index])
    end
    local demoted = 0
    local drift = 0
    for index, id in ipairs(moonlets) do
        if entity.is_demoted(id) then
            demoted = demoted + 1
        end
        local rx, ry, rz = moon_offset(id)
        drift = math.max(drift, math.abs(math.sqrt(rx * rx + ry * ry + rz * rz) - moonlet_radii[index]) / moonlet_radii[index])
    end
    local rails = physics.is_on_rails()
    gamestate.set("orbit_warp", warp_levels[warp_index])
    gamestate.set("orbit_rails", rails and 1 or 0)
    gamestate.set("orbit_demoted", demoted)
    gamestate.set("orbit_drift", drift)
    ui.set_text(warp_id, string.format("WARP x%d%s", warp_levels[warp_index], rails and "  ON RAILS" or ""))
end

function on_joint_break(a, b)
    gamestate.set("orbit_scene_joint_break", 1)
    gamestate.set("orbit_scene_joint_of", entity.get_name(a))
    log.info("Far orbit: the mooring of " .. entity.get_name(a) .. " snapped.")
end

function on_update(dt)
    local started = time.now()
    if leaving or ui.is_transition_active() then
        return
    end
    if docked_clock >= 0 then
        docked_clock = docked_clock + dt
        if docked_clock >= docked_delay then
            leave()
        end
        return
    end
    if input.is_action_just_pressed("pause") then
        leave()
        return
    end
    if camera_id == 0 then
        return
    end
    if not launched then
        launch_moonlets()
    end
    update_warp()
    local tender_charge = update_tender()
    ring_clock = ring_clock + dt * ring_rate
    if ring_id ~= 0 then
        entity.set_field(ring_id, "DebrisField", "time", ring_clock)
        gamestate.set("orbit_ring_clock", entity.get_field(ring_id, "DebrisField", "time") or -1)
    end
    if input.is_action_just_pressed("orbit_relay_full") then
        set_relay_full(not relay_full_on)
    end
    update_outpost()
    if input.is_action_just_pressed("orbit_map") then
        set_map(not map_on)
    end
    if map_on then
        update_map()
        update_sound(0)
        ui.set_text(objective_id, "Map: M goes back to the cockpit")
        return
    end
    local x, y, z = transform.get_world_position(camera_id)
    if input.is_action_just_pressed("orbit_jump") then
        local step = at_relay and -relay_offset or relay_offset
        at_relay = not at_relay
        x = x + step
        transform.set_world_position(camera_id, x, y, z)
    end
    if input.is_action_just_pressed("orbit_land") then
        land()
        x, y, z = transform.get_world_position(camera_id)
    end
    if input.is_action_just_pressed("orbit_pebble") then
        land_on_pebble()
        x, y, z = transform.get_world_position(camera_id)
    end
    if input.is_action_just_pressed("orbit_swing") then
        swing_satellite()
    end
    if input.is_action_just_pressed("orbit_burn") then
        request_burn()
    end
    update_burn()
    if input.is_action_just_pressed("orbit_relay_view") then
        set_relay_view(not relay_view_on)
    end
    if input.is_action_just_pressed("orbit_msaa") then
        settings.set_quality("msaa_samples", settings.get_quality("msaa_samples") > 1 and 1 or 4)
    end
    if input.is_action_just_pressed("orbit_temporal") then
        settings.set_quality("temporal", settings.get_quality("temporal") > 0 and 0 or 1)
    end
    gamestate.set("orbit_msaa", settings.get_quality("msaa_samples"))
    gamestate.set("orbit_temporal", settings.get_quality("temporal"))
    if input.is_action_just_pressed("orbit_shadow_cache") then
        settings.set_quality("shadow_cache_frames", settings.get_quality("shadow_cache_frames") > 1 and 1 or 8)
    end
    local shadows = scene.get_shadow_stats()
    gamestate.set("orbit_shadow_cache", settings.get_quality("shadow_cache_frames"))
    gamestate.set("orbit_cascades_drawn", shadows.cascades_drawn)
    gamestate.set("orbit_cascades_reused", shadows.cascades_reused)
    if input.is_action_just_pressed("orbit_residency") then
        settings.set_quality("far_body_pixels", settings.get_quality("far_body_pixels") > 0 and 0 or 64)
    end
    local bodies = scene.get_residency()
    gamestate.set("orbit_far_body_pixels", settings.get_quality("far_body_pixels"))
    gamestate.set("orbit_bodies_resident", bodies.resident)
    gamestate.set("orbit_bodies_far", bodies.far)
    gamestate.set("orbit_body_restores", bodies.restores)
    local satellite_orbit = physics.get_orbit(satellite_id)
    gamestate.set("orbit_satellite_anomaly", satellite_orbit ~= nil and satellite_orbit.mean_anomaly or -1)
    if site ~= nil then
        update_landing()
        if on_pebble then
            update_rocks()
        end
    end
    local distance = debris_distance(x, y, z)
    update_dashboard(distance)
    if distance <= dock_distance then
        docked_clock = 0
        gamestate.set("orbit_docked", 1)
        gamestate.set("level_orbit_done", 1)
        entity.set_hud_marker_enabled(debris_id, false)
        sound.play("sounds/ui/victory.wav")
        ui.set_text(objective_id, "Docked with the debris: back to the observatory")
        return
    end
    ui.set_text(objective_id, string.format("Objective: dock with the debris (%.0f m)", distance))
    local ox, oy, oz = scene.get_world_origin()
    local altitude = planet_id ~= 0 and scene.get_planet_altitude(planet_id, camera_id) or 0
    local script_ms = (time.now() - started) * 1000.0
    gamestate.set("orbit_script_ms", script_ms)
    ui.set_text(readout_id, string.format(
        "Camera in the world: %.3f, %.3f, %.3f m\nWorld origin: %.0f, %.0f, %.0f m\n%s altitude: %.1f km, cells loaded: %d\nScript: %.2f ms\nShadow cascades: %d drawn, %d reused (K)\nBodies: %d resident, %d far, %.1f MB (B), tender: %.0f %% in the %s",
        x, y, z, ox, oy, oz, planet, altitude / 1000.0, scene.get_loaded_world_cells(), script_ms,
        shadows.cascades_drawn, shadows.cascades_reused, bodies.resident, bodies.far, bodies.resident_mb,
        tender_charge, tender_dark and "dark" or "sun"))
end
