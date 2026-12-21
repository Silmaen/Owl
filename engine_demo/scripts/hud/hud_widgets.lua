-- The editor-like HUD widgets on one screen: a table whose header sorts it and whose rows are selected. Escape returns
-- to the hub.
-- Demonstrates: UiTable, ui.table_set_rows, ui.table_get_row, ui.table_get_selected, onSortCallback, onSelectCallback,
-- gamestate.

local leaving = false

function on_create()
    gamestate.set("table_sorted_column", 0)
    gamestate.set("table_sorted_ascending", 1)
    gamestate.set("table_selected", "")
    gamestate.set("table_selected_row", 0)
    gamestate.set("table_rows", ui.table_get_count(ui.find("Stock")))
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
