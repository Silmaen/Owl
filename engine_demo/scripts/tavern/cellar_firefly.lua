-- The firefly of the cellar: a `Persistent` entity, so it follows the player up the ladder into the tavern (and back
-- down), with its light and its flight. P keeps a copy of it: the script writes the firefly as a prefab of the game
-- (`user://prefabs/cellar_firefly.owlprefab`, in the user directory beside the saves) and spawns that prefab back next
-- to it; the copy is persistent too and follows the player as well.
-- Demonstrates: save.write_prefab, scene.spawn_prefab of a user prefab, entity.is_persistent, the Persistent component.

properties = {
    { name = "copy_key", type = "int", default = 80 },  -- P
    { name = "prefab_name", type = "string", default = "cellar_firefly" },
}

function on_update(dt)
    -- Only the first firefly answers the key: the copies run this script too.
    if scene.find_entity("CellarFirefly") ~= entity_id or not input.is_key_just_pressed(copy_key) then
        return
    end
    local path = save.write_prefab(entity_id, prefab_name)
    if path == nil then
        return
    end
    local x, y, z = transform.get_position(entity_id)
    local copy = scene.spawn_prefab(path, x + 0.6, y, z + 0.4)
    if copy ~= 0 and entity.is_persistent(copy) then
        gamestate.set("firefly_copies", gamestate.get("firefly_copies", 0) + 1)
    end
end
