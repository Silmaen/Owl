-- A crate in the turning habitat of the planet walk: it falls away from the axis onto the floor of the ring.
-- Demonstrates: the Axial GravitySource and physics.get_contacts (where and how hard the crate lands).

function on_late_update(dt)
    for _, contact in ipairs(physics.get_contacts(entity_id)) do
        gamestate.set("habitat_landing_impulse", contact.impulse)
        gamestate.set("habitat_landing_normal_y", contact.ny)
    end
end
