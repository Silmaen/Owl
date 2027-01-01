-- A game whose saves outlive its updates. A colony kept in a gamestate table (nested tables and arrays) is saved,
-- changed, then loaded back; the script then plays the update of the game: before the load only the first migration
-- is declared, after it the second too, so the save of the first version is migrated when it loads. An autosave
-- policy is set and its slot is written without any save_game call.
-- Demonstrates: gamestate tables, save.write_async, save.load_game, save.register_migration, save.set_autosave,
-- save.has_save.

local reloaded = gamestate.get("loaded_from_save", false)

-- Version 1: the coins were stored as `gold`.
save.register_migration(1, function()
    gamestate.set("gold", gamestate.get("old_gold", 0))
end)

-- Version 2 (declared by the updated game only): the coins move into a `wallet` table.
if reloaded then
    save.register_migration(2, function()
        local wallet = {gold = gamestate.get("gold", 0), gems = 0}
        gamestate.remove("gold")
        gamestate.set("wallet", wallet)
    end)
end

local frames = 0
local leaving = false

function on_create()
    if reloaded then
        return
    end
    gamestate.set("gold", 10)
    gamestate.set("colony", {name = "Alpha", pop = 12, stock = {iron = 3, tags = {"mining", "base"}}, ids = {1, 2, 3}})
    gamestate.set("saved", 0)
end

function on_update(dt)
    -- Escape (the pause action) goes back to the hub.
    if not leaving and input.is_action_just_pressed("pause") then
        leaving = true
        scene.transition_to("scenes/world_map.owl", "fade_out", 0.3)
        return
    end
    frames = frames + 1
    if not reloaded then
        if frames == 3 then
            gamestate.set("saved", 1)
            -- Written by a worker; the load below waits for it.
            save.write_async(1)
        elseif frames == 6 then
            -- Played on after the save: this state is lost by the load.
            gamestate.set("colony", {name = "Changed"})
        elseif frames == 9 then
            save.load_game(1)
        end
        return
    end
    if frames == 2 then
        local colony = gamestate.get("colony", {})
        local table_ok = colony.name == "Alpha" and colony.stock ~= nil and colony.stock.tags[2] == "base"
            and #colony.ids == 3
        gamestate.set("table_ok", table_ok and 1 or 0)
        local wallet = gamestate.get("wallet")
        gamestate.set("migrated_ok", (wallet ~= nil and wallet.gold == 10 and gamestate.get("gold") == nil) and 1 or 0)
        save.set_autosave(0.1, false, 7)
    elseif frames == 30 then
        gamestate.set("autosave_ok", save.has_save(7) and 1 or 0)
    end
end
