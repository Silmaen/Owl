-- Entry script of the test.sandbox pack: granted `store` only, it records in the game state which guarded bindings
-- it reaches (1) and which ones raise the permission error (0).

local function reaches(call)
    local ok, err = pcall(call)
    if ok then
        return 1
    end
    return string.find(tostring(err), "permission", 1, true) and 0 or -1
end

function on_create()
    gamestate.set("sandbox_network", reaches(function() return net.get_role() end))
    gamestate.set("sandbox_user_files", reaches(function() return save.list_saves() end))
    gamestate.set("sandbox_settings", reaches(function() settings.set("volume", 1) end))
    gamestate.set("sandbox_store", reaches(function() return store.is_achievement_unlocked("none") end))
    gamestate.set("sandbox_game", reaches(function() return scene.find_entities("PickupAmmo1") end))
end
