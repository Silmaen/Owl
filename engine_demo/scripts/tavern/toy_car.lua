-- The toy car on the tavern floor: a `WheeledVehicle` with four sprung wheels, the rear pair driven and the front pair
-- steering. I / K drive forward and back, J / L steer, B brakes. The wheels of the mesh follow their suspensions.
-- Demonstrates: physics.set_vehicle_input, physics.get_wheel, physics.get_vehicle_speed, the WheeledVehicle component,
-- on_late_update (the wheels placed on the pose the frame draws), physics.get_interpolation_alpha and physics.set_wheel
-- (braking while steering brakes the inner side only).

properties = {
    { name = "forward_key", type = "int", default = 73 },  -- I
    { name = "reverse_key", type = "int", default = 75 },  -- K
    { name = "left_key", type = "int", default = 74 },     -- J
    { name = "right_key", type = "int", default = 76 },    -- L
    { name = "brake_key", type = "int", default = 66 },    -- B
}

local wheel_names = { "ToyCarWheel1", "ToyCarWheel2", "ToyCarWheel3", "ToyCarWheel4" }
local wheel_entities = {}
local rest_positions = {}
-- Height of the top of the suspensions in the frame of the car (the attachment points of its WheeledVehicle).
local attach_height = -0.05

local function axis(positive, negative)
    local value = 0
    if input.is_key_pressed(positive) then
        value = value + 1
    end
    if input.is_key_pressed(negative) then
        value = value - 1
    end
    return value
end

function on_create()
    for index, name in ipairs(wheel_names) do
        local wheel = scene.find_entity(name)
        wheel_entities[index] = wheel
        if wheel ~= 0 then
            local x, y, z = transform.get_position(wheel)
            rest_positions[index] = { x, y, z }
        end
    end
end

function on_update(dt)
    local brake = 0
    if input.is_key_pressed(brake_key) then
        brake = 1
    end
    -- Braking while steering brakes the inner side only: the car pivots on it.
    local steer = axis(right_key, left_key)
    for index = 1, 4 do
        local left = index % 2 == 1
        physics.set_wheel(entity_id, index, { brake = ((left and steer > 0) or (not left and steer < 0)) and 0 or 1 })
    end
    physics.set_vehicle_input(entity_id, axis(forward_key, reverse_key), steer, brake)
    gamestate.set("toy_car_speed", physics.get_vehicle_speed(entity_id))
end

function on_late_update(dt)
    gamestate.set("toy_car_alpha", physics.get_interpolation_alpha())
    for index, wheel in ipairs(wheel_entities) do
        local rest = rest_positions[index]
        if wheel ~= 0 and rest ~= nil then
            local contact, suspension = physics.get_wheel(entity_id, index)
            if suspension > 0 then
                transform.set_position(wheel, rest[1], attach_height - suspension, rest[3])
            end
        end
    end
end
