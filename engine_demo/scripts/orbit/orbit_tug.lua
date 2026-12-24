-- Salvage tug of the far orbit, moored to a buoy by the station: an articulated body. The tug is one rigid assembly of
-- four entities, its hull with a booster (its nozzle below it) and a solar panel merged as parts (`PhysicBody` part of the parent body): the
-- assembly weighs the three, its centre of mass sits between them. The booster pushes at its own place on the tug
-- (`physics.add_force` on a part), off the centre of mass, so the tug turns as it pulls. The thrust grows until the
-- mooring, a distance joint with a break force, snaps (`on_joint_break`); `stage_delay` seconds later the booster is
-- spent and breaks off with its nozzle, the solar panel jettisoned in the same call (`physics.detach` with a list, the
-- booster with `subtree`): the stage flies on as one body of its own, weighing both, and the lighter tug coasts. The booster reads its own speed while it is a part (the speed of the
-- assembly at its place); `hide_delay` seconds after the separation the spent stage drifts out of sight
-- (`entity.set_visible`), its body flying on.
-- Demonstrates: physics.add_force, physics.detach, physics.get_mass, physics.get_assembly, physics.get_velocity on a
-- part, entity.set_visible, on_joint_break, gamestate.

properties = {
    { name = "booster", type = "string", default = "TugBooster" },
    { name = "nozzle", type = "string", default = "TugNozzle" },
    { name = "panel", type = "string", default = "TugPanel" },
    { name = "thrust", type = "float", default = 4.0, min = 0 },      -- newtons at the start
    { name = "thrust_ramp", type = "float", default = 6.0, min = 0 }, -- newtons gained per second
    { name = "stage_delay", type = "float", default = 2.0, min = 0 },
    { name = "hide_delay", type = "float", default = 1.0, min = 0 },
}

local booster_id = 0
local nozzle_id = 0
local panel_id = 0
local force = 0
local snapped_for = -1
local separated_for = -1

function on_create()
    booster_id = scene.find_entity(booster)
    nozzle_id = scene.find_entity(nozzle)
    panel_id = scene.find_entity(panel)
    force = thrust
    gamestate.set("orbit_tether_snapped", 0)
    gamestate.set("orbit_stage_separated", 0)
    gamestate.set("orbit_stage_whole", 0)
    gamestate.set("orbit_stage_hidden", 0)
    gamestate.set("orbit_panel_free", 0)
    gamestate.set("orbit_booster_speed", 0)
    gamestate.set("orbit_tug_mass", physics.get_mass(entity_id))
end

-- A steady force goes in on_tick: one push per simulation step, whatever the frame rate.
local function hide_spent_stage(dt)
    if separated_for < 0 or gamestate.get("orbit_stage_hidden", 0) == 1 then
        return
    end
    separated_for = separated_for + dt
    if separated_for >= hide_delay then
        gamestate.set("orbit_stage_hidden", entity.set_visible(booster_id, false) and 1 or 0)
    end
end

function on_tick(dt)
    if booster_id == 0 then
        return
    end
    if physics.get_assembly(booster_id) == nil then
        hide_spent_stage(dt)
        return
    end
    local vx, vy, vz = physics.get_velocity(booster_id)
    gamestate.set("orbit_booster_speed", math.sqrt(vx * vx + vy * vy + (vz or 0) * (vz or 0)))
    physics.add_force(booster_id, force, 0, 0)
    force = force + thrust_ramp * dt
    if snapped_for < 0 then
        return
    end
    snapped_for = snapped_for + dt
    if snapped_for >= stage_delay then
        physics.detach({ { booster_id, subtree = true }, panel_id })
        separated_for = 0
        gamestate.set("orbit_stage_separated", 1)
        gamestate.set("orbit_stage_whole", physics.get_assembly(nozzle_id) == booster_id and 1 or 0)
        gamestate.set("orbit_panel_free", physics.get_assembly(panel_id) == nil and 1 or 0)
        gamestate.set("orbit_tug_mass", physics.get_mass(entity_id))
    end
end

function on_joint_break(other_id)
    snapped_for = 0
    gamestate.set("orbit_tether_snapped", 1)
end
