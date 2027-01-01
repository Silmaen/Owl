-- The editor-like HUD widgets on one screen: a table whose header sorts it and whose rows are selected. Escape returns
-- to the hub.
-- A reorderable list of jobs, whose rows are dragged onto each other to reorder and onto a bin to remove (UiDragDrop);
-- a new job is typed on the keyboard, in the layout of the system, and Enter adds it at the end of the queue.
-- Demonstrates: UiTable, ui.table_set_rows, ui.table_get_row, ui.table_get_selected, onSortCallback, onSelectCallback,
-- UiList reorderable and onReorderCallback, UiDragDrop (dragSource, dropTarget, accepts, onDropCallback),
-- ui.list_set_row, ui.list_set_count, ui.is_dragging, input.get_typed_text, UiPlot (ui.plot_add_series,
-- ui.plot_add_point, ui.plot_set_points, ui.plot_get_count), UiImage previewSource and ui.set_image_preview (a mesh
-- drawn as a thumbnail, scene.has_preview), a UiText with markup and its link (on_text_link), a label pinned to a
-- moving beacon and a marker kept on the screen edge towards a far point (UiRect follow), scene.entity_to_viewport,
-- a dashed leader line from the bin to the beacon (UiLine ends attached, ui.get_line_path), gamestate.
-- UiWindow resizable, collapsible, onMoveCallback, onResizeCallback and onCollapseCallback, UiProgressBar filling
-- upwards and as a radial gauge.
-- The Controls window, folded at start: UiCheckbox and its radio group, UiDropdown, UiTree on a UiList
-- (onToggleCallback, ui.get_tree_selected; icon, detail and colour of a node), ui.open_menu with a title, a disabled
-- row, a check mark that keeps the menu open and a submenu wider than its menu; a second tree takes its icons from a
-- sprite sheet (UiList iconColumns and iconRows, node iconFrame and iconColor).

local leaving = false
local followed = false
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
    gamestate.set("grid_shown", 0)
    gamestate.set("mode", "build")
    gamestate.set("planet", "")
    gamestate.set("part", 0)
    gamestate.set("part_folded", 1)
    gamestate.set("part_action", "none")
    gamestate.set("part_followed", 0)
    gamestate.set("controls_folded", 1)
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

-- The label follows the beacon by its UiRect alone; the script only writes where the frame draws the beacon.
function on_late_update(dt)
    local beacon = scene.find_entity("Beacon")
    local label = ui.find("BeaconLabel")
    local px, py = scene.entity_to_viewport(beacon)
    local x, y, w, h = ui.get_rect(label)
    if px ~= nil and x ~= nil then
        ui.set_text(label, string.format("Beacon %d, %d", math.floor(px), math.floor(py)))
        gamestate.set("follow_dx", math.abs(x + w * 0.5 - px))
        gamestate.set("follow_above", (y + h < py) and 1 or 0)
    end
    -- The leader line ends on the beacon, its start on the bin, without a script moving it.
    local path = ui.get_line_path(ui.find("BeaconLeader"))
    if path ~= nil and px ~= nil then
        gamestate.set("leader_dx", math.abs(path[#path - 1] - px) + math.abs(path[#path] - py))
    end
    -- The home marker sits on the right edge, its far point being off screen.
    local hx, _, hw = ui.get_rect(ui.find("HomeMarker"))
    local vw = scene.get_viewport_size()
    if hx ~= nil then
        gamestate.set("home_gap", vw - (hx + hw))
    end
end

-- The Tanks window was dragged, resized or folded: its place and size are what ui.set_offset and ui.set_size take.
function on_tanks_changed()
    gamestate.set("tanks_x", _window_x)
    gamestate.set("tanks_width", _window_width)
    gamestate.set("tanks_folded", _window_collapsed and 1 or 0)
end

-- The fold button of the Controls window: `_window_collapsed` is its new state.
function on_controls_folded()
    gamestate.set("controls_folded", _window_collapsed and 1 or 0)
end

-- The check box, then the two radio buttons of the mode: only the one being checked sets it.
function on_grid_changed()
    gamestate.set("grid_shown", _checkbox_checked and 1 or 0)
end

function on_build_changed()
    if _checkbox_checked then
        gamestate.set("mode", "build")
    end
end

function on_fly_changed()
    if _checkbox_checked then
        gamestate.set("mode", "fly")
    end
end

-- `_dropdown_text` is the chosen option.
function on_planet_changed()
    gamestate.set("planet", _dropdown_text)
end

-- The tree's list selection: the selected node is 1-based.
function on_part_picked()
    gamestate.set("part", ui.get_tree_selected(ui.find("Parts")))
end

-- An arrow of the tree: `_tree_expanded` is the new state of the node, 1 when it is folded.
function on_part_toggled()
    gamestate.set("part_folded", _tree_expanded and 0 or 1)
end

-- The button opens a menu on its right: the title and the disabled row cannot be chosen, Follow keeps it open. The
-- submenu of Send to is wider than the menu: its longest row sets its width.
function on_part_menu_open()
    local x, y, width = ui.get_rect(ui.find("PartMenu"))
    ui.open_menu({
        {text = "Part", header = true},
        {text = "Rename", id = "rename"},
        {text = "Duplicate", id = "duplicate", enabled = false},
        {text = "Follow", id = "follow", checked = followed, keep_open = true},
        {text = "Send to", items = {
            {text = "Mars", id = "send_mars"},
            {text = "Titan", id = "send_titan"},
            {text = "Send to a station of the outer belt, by the longest route", id = "send_belt"},
        }},
        {text = "Delete", id = "delete"},
    }, x + width, y, "on_part_menu", {border_color = {0.4, 0.5, 0.7}, check_color = {0.5, 1, 0.5}})
end

-- The menu's callback: `_menu_id` names the chosen row, `_menu_checked` is its mark after the click.
function on_part_menu()
    if _menu_id == "follow" then
        followed = _menu_checked
        gamestate.set("part_followed", followed and 1 or 0)
        return
    end
    gamestate.set("part_action", _menu_id)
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
    -- The gauges of the Tanks window: two bars filling upwards, a dial and a pie.
    ui.set_progress(ui.find("TankFuel"), 1 - (phase * 0.05) % 1)
    ui.set_progress(ui.find("TankAir"), 0.5 + 0.4 * math.sin(phase * 0.5))
    ui.set_progress(ui.find("TankThrottle"), 0.5 + 0.5 * math.sin(phase))
    ui.set_progress(ui.find("TankCharge"), (phase * 0.1) % 1)
    type_job()
    -- Escape (the pause action) goes back to the hub.
    if not leaving and input.is_action_just_pressed("pause") then
        leaving = true
        scene.transition_to("scenes/world_map.owl", "fade_out", 0.3)
    end
end
