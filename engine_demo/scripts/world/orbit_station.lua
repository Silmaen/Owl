-- A small station orbiting the orange rock of subspace 1: a hub and an arm joined by a servo that holds the arm open.
-- When the subspace goes on rails the two bodies follow one orbit and the servo keeps its pose; back in the solver the
-- joint has nothing to pull together.
-- Demonstrates: PhysicJoint on rails, physics.set_velocity, physics.get_joint_position.

properties = {
    { name = "arm", type = "string", default = "StationArm" },
    { name = "speed", type = "float", default = 1.056 }, -- metres per second, a circular orbit
}

local arm_id = 0

function on_create()
    arm_id = scene.find_entity(arm)
    physics.set_velocity(entity_id, speed, 0, 0)
    physics.set_velocity(arm_id, speed, 0, 0)
end

function on_update(dt)
    gamestate.set("station_arm_angle", physics.get_joint_position(arm_id))
end
