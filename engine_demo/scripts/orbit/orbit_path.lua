-- The path of the first moonlet around the moon, redrawn each frame: a closed ring of `point_count` points through the
-- moonlet, in the plane of its orbit, written in double precision one astronomical unit from the world's zero. The
-- `Polyline` keeps its points when the floating origin moves and draws them two pixels wide whatever the distance.
-- The coordinates table is filled in place, so the ring allocates nothing once it is drawn.
-- Demonstrates: polyline.set_points, polyline.get_count, transform.get_world_position (double precision).

properties = {
    { name = "centre", type = "string", default = "Moon" },
    { name = "body", type = "string", default = "Moonlet0" },
    { name = "point_count", type = "int", default = 360, min = 3 },
}

local centre_id = 0
local body_id = 0
local coords = {}

function on_create()
    centre_id = scene.find_entity(centre)
    body_id = scene.find_entity(body)
end

function on_update(dt)
    if centre_id == 0 or body_id == 0 then
        return
    end
    local cx, cy, cz = transform.get_world_position(centre_id)
    local bx, by, bz = transform.get_world_position(body_id)
    local radius = math.sqrt((bx - cx) ^ 2 + (bz - cz) ^ 2)
    local phase = math.atan2(bz - cz, bx - cx)
    for index = 0, point_count - 1 do
        local angle = phase + 2 * math.pi * index / point_count
        coords[index * 3 + 1] = cx + radius * math.cos(angle)
        coords[index * 3 + 2] = by
        coords[index * 3 + 3] = cz + radius * math.sin(angle)
    end
    polyline.set_points(entity_id, coords)
    gamestate.set("orbit_path_points", polyline.get_count(entity_id) or 0)
end
