-- Job of the generated caves: the longest way of a cave, between the two cells the most steps apart.
-- Demonstrates: a module run by `jobs.start`, which returns the function to run: plain data in (`width`, `height` and
--               the buffer `walls`, one byte a cell, 1 for a wall), plain data out (`steps` and `cells`, the way).
--
-- Every open cell is flooded in turn, some hundred thousand steps in all: far more than a frame has time for.

-- Floods the cave from a cell: the last cell reached, its steps and the cell each one was reached from.
local function flood(cave, start)
    local width, walls = cave.width, cave.walls
    local size = width * cave.height
    local from = table.create(size, -1)
    local queue, steps = { start }, { 0 }
    from[start + 1] = start
    local head, tail = 1, 1
    local function visit(cell, previous, step)
        if from[cell + 1] == -1 and buffer.readu8(walls, cell) == 0 then
            from[cell + 1] = previous
            tail = tail + 1
            queue[tail] = cell
            steps[tail] = step
        end
    end
    while head <= tail do
        local cell, step = queue[head], steps[head] + 1
        local x = cell % width
        if x > 0 then
            visit(cell - 1, cell, step)
        end
        if x < width - 1 then
            visit(cell + 1, cell, step)
        end
        if cell >= width then
            visit(cell - width, cell, step)
        end
        if cell + width < size then
            visit(cell + width, cell, step)
        end
        head = head + 1
    end
    return queue[tail], steps[tail], from
end

return function(cave)
    local best, first, last = -1, 0, 0
    for cell = 0, cave.width * cave.height - 1 do
        if buffer.readu8(cave.walls, cell) == 0 then
            local farthest, steps = flood(cave, cell)
            if steps > best then
                best, first, last = steps, cell, farthest
            end
        end
    end
    if best < 0 then
        error("the cave has no open cell")
    end
    local _, _, from = flood(cave, first)
    local cells = { last }
    while last ~= first do
        last = from[last + 1]
        cells[#cells + 1] = last
    end
    return { steps = best, cells = cells }
end
