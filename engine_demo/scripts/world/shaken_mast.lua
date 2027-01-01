-- A tall mast on a hull whose engine pushes it from side to side. The assembly is one rigid body: the solver, the
-- colliders and the transforms stay straight, while the drawing bends under the torque through each link (`flexibility`
-- of `AssemblyDrawing` in the scene). The script reads the same loads and keeps the largest torque at the foot.
-- Demonstrates: AssemblyDrawing flexibility, physics.add_force, physics.read_part_loads.

properties = {
    { name = "push", type = "number", default = 9000 },
    { name = "period", type = "number", default = 2.5 },
}

local time = 0
local loads = nil
local strongest = 0

function on_tick(dt)
    physics.add_force(entity_id, push * math.cos(2 * math.pi * time / period), 0, 0)
    time = time + dt
    loads = physics.read_part_loads(entity_id, loads)
    for i = 2, loads.count do
        strongest = math.max(strongest, loads.torque[i])
    end
    gamestate.set("mast_torque_nm", math.floor(strongest + 0.5))
end
