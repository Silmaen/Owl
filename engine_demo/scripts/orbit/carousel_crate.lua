-- A crate carried round by the turning pad of the planet walk: once at rest on the pad it leaves the solver and rides it
-- frozen, drawn in blue; until then it is yellow.
-- Demonstrates: the Freeze at Rest field of a PhysicBody, physics.is_frozen, entity.set_tint.

local frozen = false

function on_create()
    gamestate.set("carousel_frozen", 0)
end

function on_tick(dt)
    local now = physics.is_frozen(entity_id)
    if now == frozen then
        return
    end
    frozen = now
    gamestate.set("carousel_frozen", frozen and 1 or 0)
    if frozen then
        entity.set_tint(entity_id, 0.4, 0.7, 1)
    else
        entity.set_tint(entity_id, 1, 1, 1)
    end
end
