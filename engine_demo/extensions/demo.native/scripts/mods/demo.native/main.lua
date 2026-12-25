-- Entry script of the demo.native mod: three fireflies around the fountain of the hub. The native plugin of the pack
-- flies them (a physics step on their `demo.native.Firefly` component), draws their glow (the `native_glow` layer)
-- and gives `demo_native.wave`, which pulses the glow here. `native_wave` and `native_orbit` show the plugin at work.

local fireflies = {}
local time = 0

function on_scene_load()
    local anchors = scene.find_entities("FountainSound")
    if #anchors == 0 then
        return
    end
    local x, y = transform.get_position(anchors[1])
    for index = 1, 3 do
        local firefly = scene.spawn_prefab("prefabs/demo_native/firefly.owlprefab", x, y, 0.6)
        if firefly ~= 0 then
            entity.set_field(firefly, "demo.native.Firefly", "centre", { x = x, y = y })
            entity.set_field(firefly, "demo.native.Firefly", "radius", 1.2 + 0.5 * index)
            entity.set_field(firefly, "demo.native.Firefly", "speed", 0.6 + 0.35 * index)
            entity.set_field(firefly, "demo.native.Firefly", "angle", 2.1 * index)
            table.insert(fireflies, { id = firefly, x = x, y = y })
        end
    end
end

function on_update(dt)
    -- Without its plugin (a game that refuses native plugins, a platform without the binary) the function is absent.
    local plugin = _G.demo_native
    if plugin == nil then
        return
    end
    time = time + dt
    local wave = plugin.wave({ time = time, amplitude = 0.15, frequency = 0.8 })
    gamestate.set("native_wave", wave.value)
    local moved = 0
    for _, firefly in ipairs(fireflies) do
        entity.set_field(firefly.id, "demo.native.Firefly", "glow", 0.4 + wave.value)
        local fx, fy = transform.get_position(firefly.id)
        moved = math.max(moved, math.abs(fx - firefly.x) + math.abs(fy - firefly.y))
    end
    gamestate.set("native_orbit", moved)
end
