-- The editor-like HUD widgets on one screen: a table whose header sorts it and whose rows are selected. Escape returns
-- to the hub.
-- A reorderable list of jobs, whose rows are dragged onto each other to reorder and onto a bin to remove (UiDragDrop);
-- a new job is typed on the keyboard, in the layout of the system, and Enter adds it at the end of the queue.
-- Demonstrates: UiTable, ui.table_set_rows, ui.table_get_row, ui.table_get_selected, onSortCallback, onSelectCallback,
-- UiList reorderable and onReorderCallback, UiDragDrop (dragSource, dropTarget, accepts, onDropCallback),
-- ui.list_set_row, ui.list_set_count, ui.is_dragging, input.get_typed_text, UiPlot (ui.plot_add_series,
-- ui.plot_add_point, ui.plot_set_points, ui.plot_get_count), UiImage previewSource and ui.set_image_preview (a mesh
-- drawn as a thumbnail, scene.has_preview), a UiText with markup and its link (on_text_link), gamestate.

local leaving = false
local frames = 0
local luaTarget
local phase = 0
local sine
local cosine
local queue = {"Mine iron", "Smelt copper", "Build a rail", "Hire a pilot", "Launch"}
local draft = ""
local textLinks = 0

-- The job being typed, shown in its field.
local function show_draft()
    ui.set_text(ui.find("NewJob"), draft == "" and "Type a job, Enter adds it" or (draft .. "_"))
    gamestate.set("job_draft", draft)
end

-- Typed characters join the draft, the erase action removes its last character (a whole UTF-8 sequence), Enter adds it.
local function type_job()
    draft = draft .. input.get_typed_text()
    if input.is_action_just_pressed("text_erase") then
        draft = draft:gsub("[\0-\x7F\xC2-\xF4][\x80-\xBF]*$", "")
    end
    if input.is_action_just_pressed("ui_accept") and draft ~= "" then
        queue[#queue + 1] = draft
        draft = ""
        ui.list_set_count(ui.find("Queue"), #queue)
        ui.list_invalidate(ui.find("Queue"))
        gamestate.set("queue_count", #queue)
        gamestate.set("queue_last", queue[#queue])
    end
    show_draft()
end

function on_create()
    gamestate.set("table_sorted_column", 0)
    gamestate.set("table_sorted_ascending", 1)
    gamestate.set("table_selected", "")
    gamestate.set("table_rows", ui.table_get_count(ui.find("Stock")))
    ui.list_set_count(ui.find("Queue"), #queue)
    gamestate.set("queue_first", queue[1])
    gamestate.set("queue_count", #queue)
    gamestate.set("bin_payload", "")
    gamestate.set("preview_authored", 0)
    gamestate.set("preview_lua", 0)
    -- A second thumbnail is asked for from the script; the first one is authored in the scene (`previewSource`).
    luaTarget = ui.set_image_preview(ui.find("PreviewLua"), "meshes/orbit/rock_b.glb", -0.3, 2.2)
    local plot = ui.find("Signal")
    sine = ui.plot_add_series(plot, "sin", 0.4, 0.8, 1.0, 1.0)
    cosine = ui.plot_add_series(plot, "cos", 1.0, 0.6, 0.3, 1.0)
    -- The first half of a turn is given at once, the rest is added a point per frame.
    local points = {}
    for i = 0, 30 do
        points[#points + 1] = i * 0.1
        points[#points + 1] = math.sin(i * 0.1)
    end
    ui.plot_set_points(plot, sine, points)
    gamestate.set("plot_points", ui.plot_get_count(plot, sine))
    gamestate.set("queue_moves", 0)
    gamestate.set("queue_to", 0)
    gamestate.set("bin_drops", 0)
    gamestate.set("queue_last", queue[#queue])
    gamestate.set("text_links", 0)
    show_draft()
end

-- A link of the rich note is clicked: the typed job is cleared.
function on_text_link(_, key)
    if key == "clear_draft" then
        draft = ""
        show_draft()
    end
    textLinks = textLinks + 1
    gamestate.set("text_links", textLinks)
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
    frames = frames + 1
    if frames == 2 then
        -- The thumbnail of the scene is drawn once the scene runs; both are named after the widget.
        gamestate.set("preview_authored", scene.has_preview("preview_4500000000000000040") and 1 or 0)
        gamestate.set("preview_lua", (luaTarget ~= nil and scene.has_preview(luaTarget)) and 1 or 0)
    end
    -- A point a frame on each line, the plot keeps the latest 120 (its `maxPoints`), the x axis is fixed to a turn.
    phase = phase + 0.05
    local plot = ui.find("Signal")
    ui.plot_add_point(plot, sine, phase % 6.28, math.sin(phase))
    ui.plot_add_point(plot, cosine, phase % 6.28, math.cos(phase))
    gamestate.set("plot_points", ui.plot_get_count(plot, sine))
    type_job()
    -- Escape (the pause action) goes back to the hub.
    if not leaving and input.is_action_just_pressed("pause") then
        leaving = true
        scene.transition_to("scenes/world_map.owl", "fade_out", 0.3)
    end
end
