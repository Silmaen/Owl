-- North needle of the voxel minimap, on the minimap camera.
-- Demonstrates: `ui.set_rotation`, a HUD widget turned about its pivot with its children (the needle and its "N").
--
-- The minimap camera turns with the player (`FollowTarget.followYaw`), so north turns on the map the other way: the
-- needle, pivoted at the centre of the map, turns by minus the yaw of the player. `compass_turn` mirrors its turn for
-- the scenario tests.

properties = {
    { name = "player", type = "string", default = "TerrainPlayer" },
    { name = "needle", type = "string", default = "MinimapNorth" },
}

local player_id, needle_id = 0, 0

function on_create()
    player_id = scene.find_entity(player)
    needle_id = ui.find(needle)
end

function on_update(dt)
    if player_id == 0 or needle_id == 0 then
        return
    end
    local _, yaw = transform.get_rotation(player_id)
    ui.set_rotation(needle_id, -yaw)
    gamestate.set("compass_turn", ui.get_rotation(needle_id))
end
