-- Two subspaces side by side: the grey-green rock is in the base subspace, the orange one in subspace 1, whose clock runs
-- eight times faster (`Subspaces:` of the scene, `Subspace` component of the rock). Both turn on the same `Spin`, so the
-- orange one turns eight times as fast. In a lockstep session each subspace has its own inputs and clock too, and a
-- player moves between them with `net.request_subspace`. Enter warps subspace 1 on rails, fifty times its time per tick,
-- and back (`net.set_subspace_rails`). Escape returns to the hub.
-- A station of two jointed bodies orbits the orange rock (`orbit_station.lua`): its servo keeps its pose on rails.
-- Between the rocks, a drone prefab (a body and its mast) is spawned at the start; the scene script hears each of its
-- entities spawn (`on_entity_spawn`), reads its hierarchy and hangs the red lamp placed in the scene under the drone
-- (`entity.set_parent`), which keeps the lamp where it stands: from then on the lamp bobs with the drone.
-- Demonstrates: Subspace, net.get_subspace_tick, net.get_subspace_rate, net.set_subspace_rails, net.get_subspace_rails,
-- net.get_subspace_time, scene.transition_to, scene.spawn_prefab,
-- on_entity_spawn in a scene script, entity.get_children, entity.get_parent, entity.set_parent.

properties = {
    { name = "drone_prefab", type = "string", default = "prefabs/orbit_drone.owlprefab" },
    { name = "lamp", type = "string", default = "DroneLamp" },
}

local leaving = false

function on_create()
    gamestate.set("drone_entities", 0)
    gamestate.set("drone_lamp_attached", 0)
    scene.spawn_prefab(drone_prefab, 0, -3, 0)
end

function on_entity_spawn(id, root_id)
    gamestate.set("drone_entities", gamestate.get("drone_entities", 0) + 1)
    if id ~= root_id then
        return
    end
    local mast = entity.get_children(root_id)[1]
    local lamp_id = scene.find_entity(lamp)
    if mast ~= nil and entity.get_parent(mast) == root_id and lamp_id ~= 0 and entity.set_parent(lamp_id, root_id) then
        gamestate.set("drone_lamp_attached", 1)
    end
end

function on_update(dt)
    gamestate.set("subspace_base_ticks", net.get_subspace_tick(0))
    gamestate.set("subspace_fast_ticks", net.get_subspace_tick(1))
    gamestate.set("subspace_fast_rate", net.get_subspace_rate(1))
    if input.is_action_just_pressed("ui_accept") then
        net.set_subspace_rails(1, net.get_subspace_rails(1) > 1 and 1 or 50)
    end
    gamestate.set("subspace_fast_rails", net.get_subspace_rails(1))
    gamestate.set("subspace_fast_time", net.get_subspace_time(1))
    gamestate.set("subspace_base_time", net.get_subspace_time(0))
    if not leaving and input.is_action_just_pressed("pause") then
        leaving = true
        scene.transition_to("scenes/world_map.owl", "fade_out", 0.3)
    end
end
