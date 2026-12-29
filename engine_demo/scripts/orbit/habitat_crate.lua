-- A crate in the turning habitat of the planet walk: it falls away from the axis onto the floor of the ring.
-- Demonstrates: the Axial GravitySource, physics.get_contacts (where and how hard the crate lands) and mesh.create with
-- normals (a crease per face) and submeshes (the top in a slot of its own); its hull collider is the runtime mesh.

-- A cube of half size h, four vertices per face so each face keeps its own normal; the top face last.
local function crate_mesh(h)
    local faces = {
        { { 1, 0, 0 }, { { h, -h, -h }, { h, h, -h }, { h, h, h }, { h, -h, h } } },
        { { -1, 0, 0 }, { { -h, -h, h }, { -h, h, h }, { -h, h, -h }, { -h, -h, -h } } },
        { { 0, 0, 1 }, { { h, -h, h }, { h, h, h }, { -h, h, h }, { -h, -h, h } } },
        { { 0, 0, -1 }, { { -h, -h, -h }, { -h, h, -h }, { h, h, -h }, { h, -h, -h } } },
        { { 0, -1, 0 }, { { -h, -h, -h }, { h, -h, -h }, { h, -h, h }, { -h, -h, h } } },
        { { 0, 1, 0 }, { { -h, h, h }, { h, h, h }, { h, h, -h }, { -h, h, -h } } },
    }
    local positions, normals, indices = {}, {}, {}
    for face, data in ipairs(faces) do
        for _, corner in ipairs(data[2]) do
            for axis = 1, 3 do
                positions[#positions + 1] = corner[axis]
                normals[#normals + 1] = data[1][axis]
            end
        end
        local base = (face - 1) * 4
        for _, corner in ipairs({ 1, 2, 3, 1, 3, 4 }) do
            indices[#indices + 1] = base + corner
        end
    end
    return positions, indices, normals
end

function on_create()
    local positions, indices, normals = crate_mesh(0.5)
    local path = mesh.create("habitat_crate", positions, indices, nil, { normals = normals, submeshes = { 30, 6 } })
    entity.set_mesh(entity_id, path)
    gamestate.set("habitat_mesh", path ~= nil and 1 or 0)
end

function on_late_update(dt)
    for _, contact in ipairs(physics.get_contacts(entity_id)) do
        gamestate.set("habitat_landing_impulse", contact.impulse)
        gamestate.set("habitat_landing_normal_y", contact.ny)
    end
end
