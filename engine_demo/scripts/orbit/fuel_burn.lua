-- A craft burning its fuel in flight: its tank is a part of the craft's body (`PhysicBody` part), and the script
-- lowers the tank's mass every tick with `physics.set_part_mass`. The mass and the centre of mass of the whole craft
-- follow, its velocity is kept.
-- Demonstrates: physics.set_part_mass, physics.get_mass, physics.get_center_of_mass, physics.set_velocity,
-- transform.get_world_position, gamestate.

properties = {
    { name = "tank", type = "string", default = "FuelTank" },
    { name = "full", type = "float", default = 100.0, min = 1 },     -- kilograms of fuel at the start
    { name = "burn_rate", type = "float", default = 40.0, min = 0 }, -- kilograms burnt per second
    { name = "speed", type = "float", default = 5.0 },
}

local tank_id = 0
local fuel = 0

function on_create()
    tank_id = scene.find_entity(tank)
    fuel = full
    physics.set_part_mass(tank_id, fuel)
    physics.set_velocity(entity_id, speed, 0, 0)
    gamestate.set("fuel_mass", physics.get_mass(entity_id))
    gamestate.set("fuel_mass_start", physics.get_mass(entity_id))
    gamestate.set("fuel_offset", physics.get_center_of_mass(entity_id) - transform.get_world_position(entity_id))
    gamestate.set("fuel_speed", speed)
end

function on_tick(dt)
    if tank_id == 0 then
        return
    end
    fuel = math.max(fuel - burn_rate * dt, 2.0)
    physics.set_part_mass(tank_id, fuel)
    gamestate.set("fuel_mass", physics.get_mass(entity_id))
    gamestate.set("fuel_offset", physics.get_center_of_mass(entity_id) - transform.get_world_position(entity_id))
    gamestate.set("fuel_speed", (physics.get_velocity(entity_id)))
end
