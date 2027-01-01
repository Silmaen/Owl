-- Caves of the procedural generation demo, on the entity of the `Tilemap`.
-- Demonstrates: `tilemap.generate` (a `.owlpcg` graph filling a tilemap layer from a seed, the same seed giving the same
--               cave), `tilemap.get_size` and `tilemap.get_cell` to count the walls, `jobs.start` and `jobs.poll` (the
--               longest way of the cave, searched on a worker thread while the walker keeps turning), `ui.set_text`
--               for the HUD and `scene.transition_to` back to the hub.
--
-- The `pcg_regenerate` action draws the next seed. The gamestate mirrors the cave for the HUD and the scenario tests:
-- `pcg_seed` is the seed of the cave shown, `pcg_walls` its wall cells, `pcg_cells` its size in cells, `pcg_way` the
-- steps of its longest way (0 while it is searched) and `pcg_walked` the cells of it the walker went over.

properties = {
    { name = "graph", type = "string", default = "pcg/caves.owlpcg" },
    { name = "label", type = "string", default = "CaveText" },
    { name = "walker", type = "string", default = "CaveWalker" },
    { name = "walk_speed", type = "float", default = 12, min = 0 },
}

local label_id = 0
local seed = 7
local leaving = false
local walker_id = 0
local turn = 0
local search = nil -- the running job
local way = nil -- the cells of the longest way, from 0, row by row
local walked = 0
local summary = ""

-- The walls of the cave, one byte a cell, for the job.
local function walls()
    local width, height = tilemap.get_size(entity_id)
    local map = buffer.create(width * height)
    local count = 0
    for y = 0, height - 1 do
        for x = 0, width - 1 do
            if tilemap.get_cell(entity_id, 0, x, y) == 1 then
                count = count + 1
                buffer.writeu8(map, y * width + x, 1)
            end
        end
    end
    return count, { width = width, height = height, walls = map }
end

local function show(text)
    if label_id ~= 0 then
        ui.set_text(label_id, summary .. "    " .. text)
    end
end

-- Searches the longest way of the cave shown; the one of the cave before is dropped.
local function start_search(cave)
    if search then
        jobs.cancel(search)
    end
    way = nil
    walked = 0
    gamestate.set("pcg_way", 0)
    gamestate.set("pcg_walked", 0)
    search = jobs.start("scripts.pcg.longest_way", cave)
    show("Searching the longest way...")
end

local function poll_search()
    local state, result = jobs.poll(search)
    if state == "running" then
        return
    end
    search = nil
    if state == "done" then
        way = result.cells
        gamestate.set("pcg_way", result.steps)
        show(string.format("Longest way: %d steps", result.steps))
    else
        log.warn("Caves: no longest way: " .. tostring(result))
    end
end

-- Turns on itself while the way is searched, then walks it from one end to the other, again and again.
local function move_walker(dt)
    if walker_id == 0 then
        return
    end
    turn = turn + 4 * dt
    transform.set_rotation(walker_id, 0, 0, turn)
    if way == nil then
        return
    end
    walked = walked + walk_speed * dt
    local cell = way[math.floor(walked) % #way + 1]
    local width, height, size = tilemap.get_size(entity_id)
    local x, y = cell % width, cell // width
    transform.set_position(walker_id, (x - (width - 1) / 2) * size, ((height - 1) / 2 - y) * size, 0.5)
    gamestate.set("pcg_walked", math.floor(walked))
end

local function generate()
    local changed, reason = tilemap.generate(entity_id, graph, seed)
    if changed == nil then
        log.warn("Caves: " .. tostring(reason))
        return
    end
    local wall_count, cave = walls()
    local cells = cave.width * cave.height
    gamestate.set("pcg_seed", seed)
    gamestate.set("pcg_walls", wall_count)
    gamestate.set("pcg_cells", cells)
    summary = string.format("Seed %d    Walls %d / %d", seed, wall_count, cells)
    start_search(cave)
end

function on_create()
    label_id = scene.find_entity(label)
    walker_id = scene.find_entity(walker)
    generate()
end

function on_update(dt)
    if leaving then
        return
    end
    if search then
        poll_search()
    end
    move_walker(dt)
    if input.is_action_just_pressed("pcg_regenerate") then
        seed = seed + 1
        generate()
    elseif input.is_action_just_pressed("pause") then
        leaving = true
        scene.transition_to("scenes/world_map.owl", "fade_out", 0.3)
    end
end
