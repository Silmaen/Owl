-- Entry script of the demo.bounty mod: a Bounty component, given to an ammo box when the level loads (the level also
-- authors one on `PickupAmmo2`, kept as it was when the mod is not mounted), pays its gold into the game state when
-- the box is picked up and tells the game with a `bounty_paid` message, which the raycast level shows.
-- `mod_bounty_time_ms` mirrors the script time of the mod in the last frame (`mods.get_times`).

components = {
    ["demo.bounty.Bounty"] = {
        { name = "gold", type = "int", default = 5, min = 0 },
    },
}

function on_scene_load()
    for _, box in ipairs(scene.find_entities("PickupAmmo1")) do
        entity.add_component(box, "demo.bounty.Bounty")
    end
end

function on_entity_destroy(id)
    local gold = entity.get_field(id, "demo.bounty.Bounty", "gold")
    if gold ~= nil then
        local total = (gamestate.get("mod_gold") or 0) + gold
        gamestate.set("mod_gold", total)
        events.emit("bounty_paid", { gold = gold, total = total })
    end
end

function on_update(dt)
    for _, pack in ipairs(mods.get_times()) do
        if pack.id == "demo.bounty" then
            gamestate.set("mod_bounty_time_ms", pack.time_ms)
        end
    end
end
