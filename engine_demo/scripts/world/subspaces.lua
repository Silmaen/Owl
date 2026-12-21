-- Two subspaces side by side: the grey-green rock is in the base subspace, the orange one in subspace 1, whose clock runs
-- eight times faster (`Subspaces:` of the scene, `Subspace` component of the rock). Both turn on the same `Spin`, so the
-- orange one turns eight times as fast. In a lockstep session each subspace has its own inputs and clock too, and a
-- player moves between them with `net.request_subspace`. Escape returns to the hub.
-- Demonstrates: Subspace, net.get_subspace_tick, net.get_subspace_rate, scene.transition_to.

local leaving = false

function on_update(dt)
    gamestate.set("subspace_base_ticks", net.get_subspace_tick(0))
    gamestate.set("subspace_fast_ticks", net.get_subspace_tick(1))
    gamestate.set("subspace_fast_rate", net.get_subspace_rate(1))
    if not leaving and input.is_action_just_pressed("pause") then
        leaving = true
        scene.transition_to("scenes/world_map.owl", "fade_out", 0.3)
    end
end
