-- The editor-like HUD widgets on one screen: a table whose header sorts it and whose rows are selected. Escape returns
-- to the hub.
-- A reorderable list of jobs, whose rows are dragged onto each other to reorder and onto a bin to remove (UiDragDrop).
-- Demonstrates: UiTable, ui.table_set_rows, ui.table_get_row, ui.table_get_selected, onSortCallback, onSelectCallback,
-- UiList reorderable and onReorderCallback, UiDragDrop (dragSource, dropTarget, accepts, onDropCallback),
-- ui.list_set_row, ui.list_set_count, ui.is_dragging, gamestate.

local leaving = false
local queue = {"Mine iron", "Smelt copper", "Build a rail", "Hire a pilot", "Launch"}

function on_create()
    gamestate.set("table_sorted_column", 0)
    gamestate.set("table_sorted_ascending", 1)
    gamestate.set("table_selected", "")
    gamestate.set("table_rows", ui.table_get_count(ui.find("Stock")))
    ui.list_set_count(ui.find("Queue"), #queue)
    gamestate.set("queue_first", queue[1])
    gamestate.set("queue_count", #queue)
    gamestate.set("bin_payload", "")
    gamestate.set("queue_moves", 0)
    gamestate.set("queue_to", 0)
    gamestate.set("bin_drops", 0)
end

-- The queue's onBindCallback: a row comes in view.
function on_queue_bind()
    ui.list_set_row(_list_entity, _row_index, queue[_row_index] or "", tostring(_row_index))
end

-- The queue's onReorderCallback: a row was dragged to another place, the model follows.
function on_queue_reordered()
    local job = table.remove(queue, _from_index)
    table.insert(queue, _to_index, job)
    ui.list_invalidate(_list_entity)
    gamestate.set("queue_first", queue[1])
    gamestate.set("queue_second", queue[2])
    gamestate.set("queue_moves", gamestate.get("queue_moves") + 1)
    gamestate.set("queue_to", _to_index)
end

-- The bin's onDropCallback: a row of the queue was dropped on it (`_drag_row`, 1-based).
function on_bin_drop()
    table.remove(queue, _drag_row)
    ui.list_set_count(ui.find("Queue"), #queue)
    ui.list_invalidate(ui.find("Queue"))
    gamestate.set("queue_first", queue[1])
    gamestate.set("queue_count", #queue)
    gamestate.set("bin_payload", _drop_payload)
    gamestate.set("bin_drops", gamestate.get("bin_drops") + 1)
end

-- The table's onSortCallback: a header was clicked (`_sort_column` is 1-based).
function on_stock_sorted()
    gamestate.set("table_sorted_column", _sort_column)
    gamestate.set("table_sorted_ascending", _sort_ascending and 1 or 0)
end

-- The table's onSelectCallback: `_selected_row` is the row of the data, whatever the sort.
function on_stock_picked()
    local row = ui.table_get_row(_table_entity, _selected_row)
    gamestate.set("table_selected", row[1])
    gamestate.set("table_selected_row", _selected_row)
end

function on_update(dt)
    -- Escape (the pause action) goes back to the hub.
    if not leaving and input.is_action_just_pressed("pause") then
        leaving = true
        scene.transition_to("scenes/world_map.owl", "fade_out", 0.3)
    end
end
