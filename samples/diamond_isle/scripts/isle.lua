-- Diamond Isle: the inventory and its hotbar, crafting, lanterns, the altar, the pause menu and the end of the game.

properties = {
    { name = "world", type = "entity", default = 0 },
    { name = "sky", type = "entity", default = 0 },
    { name = "sockets", type = "numbers", default = { 46, 29, 48, 48, 29, 48, 50, 29, 48 } },
    { name = "stack_size", type = "int", default = 64, min = 1, max = 999 },
    { name = "island_size", type = "int", default = 96, min = 16, max = 512 },
    { name = "lantern_prefab", type = "string", default = "prefabs/lantern_light.owlprefab" },
    { name = "title_scene", type = "string", default = "scenes/title.owl" },
    { name = "message_time", type = "float", default = 3.0, min = 0.5, max = 10.0 },
    { name = "wheel_delay", type = "float", default = 0.18, min = 0.0, max = 1.0 },
}

local SLOTS = 9
-- What a broken block gives; a block not listed gives itself, `false` gives nothing.
local DROPS = { grass = "dirt", stone = "cobblestone", coal_ore = "coal", diamond_ore = "diamond", leaves = false,
                snow = "dirt" }
-- The block an item places (nil: the item is not a block) and its icon.
local ITEMS = {
    dirt = { block = "dirt", icon = "dirt" },
    cobblestone = { block = "cobblestone", icon = "cobblestone" },
    sand = { block = "sand", icon = "sand" },
    gravel = { block = "gravel", icon = "gravel" },
    log = { block = "log", icon = "log_side" },
    planks = { block = "planks", icon = "planks" },
    glass = { block = "glass", icon = "glass" },
    brick = { block = "brick", icon = "brick" },
    lantern = { block = "lantern", icon = "lantern" },
    diamond = { block = "diamond", icon = "diamond" },
    coal = { icon = "coal_ore" },
}
local RECIPES = {
    { gives = "planks", count = 4, needs = { log = 1 } },
    { gives = "lantern", count = 2, needs = { coal = 1, planks = 1 } },
    { gives = "glass", count = 2, needs = { sand = 2 } },
}

local slots = {}
local selected = 1
local ids = {}
local hud = {}
local message_left = 0
local name_left = 0
local crafting = false
local paused = false
local finished = false
local last_hour = 0
local wheel_wait = 0
local stats = { broken = 0, placed = 0, crafted = 0, lanterns = 0, play_time = 0, day = 1 }
local track = ""

local function play(name)
    sound.play("sounds/sfx/" .. name .. ".wav")
end

-- The day and the night have their own music, from 6:00 and from 19:00.
local function music_for(hours)
    local wanted = (hours >= 6 and hours < 19) and "day" or "night"
    if wanted ~= track then
        track = wanted
        sound.play_music("sounds/music/" .. wanted .. ".wav", 3.0)
    end
end

local function block_id(name)
    if ids[name] == nil then
        ids[name] = voxel.find_block(world, name)
    end
    return ids[name]
end

local function say(text)
    ui.set_text(hud.message, text)
    message_left = message_time
end

-- The inventory travels in the game state, which the saves keep: `item:count` per slot, `-` for an empty one.
local function store()
    local parts = {}
    for i = 1, SLOTS do
        local slot = slots[i]
        parts[i] = slot and (slot.item .. ":" .. slot.count) or "-"
    end
    gamestate.set("inventory", table.concat(parts, ","))
    gamestate.set("selected", selected)
    for key, value in pairs(stats) do
        gamestate.set("stat_" .. key, value)
    end
end

local function restore()
    local text = gamestate.get("inventory", "")
    local i = 1
    for part in string.gmatch(text, "[^,]+") do
        local item, count = string.match(part, "([%w_]+):(%d+)")
        slots[i] = item and { item = item, count = tonumber(count) } or nil
        i = i + 1
    end
    selected = gamestate.get("selected", 1)
    for key, value in pairs(stats) do
        stats[key] = gamestate.get("stat_" .. key, value)
    end
end

local function select_block()
    local slot = slots[selected]
    local item = slot and ITEMS[slot.item]
    voxel.set_place_block(entity_id, (item and item.block) and block_id(item.block) or 0)
end

local function refresh()
    for i = 1, SLOTS do
        local slot = slots[i]
        local icon = hud.icons[i]
        if slot then
            ui.set_image(icon, "textures/icons/" .. ITEMS[slot.item].icon .. ".png")
            ui.set_visible(icon, true)
            ui.set_text(hud.counts[i], slot.count > 1 and tostring(slot.count) or "")
        else
            ui.set_visible(icon, false)
            ui.set_text(hud.counts[i], "")
        end
        if i == selected then
            ui.set_color(hud.slots[i], 0.85, 0.68, 0.25, 0.95)
        else
            ui.set_color(hud.slots[i], 0.2, 0.22, 0.24, 0.9)
        end
    end
    select_block()
end

local function count_of(item)
    local total = 0
    for i = 1, SLOTS do
        if slots[i] and slots[i].item == item then
            total = total + slots[i].count
        end
    end
    return total
end

local function add(item, count)
    for i = 1, SLOTS do
        local slot = slots[i]
        if slot and slot.item == item and slot.count < stack_size then
            local room = math.min(count, stack_size - slot.count)
            slot.count = slot.count + room
            count = count - room
            if count == 0 then
                return true
            end
        end
    end
    for i = 1, SLOTS do
        if slots[i] == nil then
            slots[i] = { item = item, count = math.min(count, stack_size) }
            count = count - slots[i].count
            if count == 0 then
                return true
            end
        end
    end
    return false
end

local function take(item, count)
    for i = SLOTS, 1, -1 do
        local slot = slots[i]
        if slot and slot.item == item then
            local used = math.min(count, slot.count)
            slot.count = slot.count - used
            count = count - used
            if slot.count == 0 then
                slots[i] = nil
            end
            if count == 0 then
                return
            end
        end
    end
end

local function show_name()
    local slot = slots[selected]
    ui.set_text(hud.item_name, slot and string.gsub(slot.item, "_", " ") or "")
    name_left = 1.5
end

local function choose(index)
    selected = (index - 1) % SLOTS + 1
    refresh()
    show_name()
    store()
end

local function altar_count()
    local diamond = block_id("diamond")
    local filled = 0
    for i = 1, #sockets, 3 do
        if voxel.get_block(world, sockets[i], sockets[i + 1] + 1, sockets[i + 2]) == diamond then
            filled = filled + 1
        end
    end
    return filled
end

local function clock_text(hours)
    local h = math.floor(hours)
    local m = math.floor((hours - h) * 60)
    return string.format("Day %d   %02d:%02d", stats.day, h, m)
end

local function duration(seconds)
    return string.format("%d min %02d s", math.floor(seconds / 60), math.floor(seconds % 60))
end

local function finish()
    finished = true
    gamestate.set("isle_won", true)
    time.set_paused(true)
    local best = settings.get("diamond_isle_best", 0)
    local record = best == 0 or stats.play_time < best
    if record then
        settings.set("diamond_isle_best", stats.play_time)
        settings.save()
    end
    save.delete_save(1)
    play("victory")
    ui.set_text(hud.stats, string.format(
            "Time on the isle      %s%s\nDays seen             %d\nBlocks broken         %d\nBlocks placed         %d\nItems crafted         %d\nLanterns lit          %d",
            duration(stats.play_time), record and "   best!" or "", stats.day, stats.broken, stats.placed, stats.crafted,
            stats.lanterns))
    ui.set_visible(hud.victory, true)
    ui.set_focus(ui.find("VictoryButton"))
end

local function check_altar()
    local filled = altar_count()
    ui.set_text(hud.gems, string.format("Altar  %d / 3", filled))
    if filled == 3 and not finished then
        finish()
    end
end

local function recipe_text(recipe)
    local needs = {}
    for item, count in pairs(recipe.needs) do
        needs[#needs + 1] = count .. " " .. item
    end
    table.sort(needs)
    return string.format("%d %s   from   %s", recipe.count, recipe.gives, table.concat(needs, ", "))
end

local function can_craft(recipe)
    for item, count in pairs(recipe.needs) do
        if count_of(item) < count then
            return false
        end
    end
    return true
end

local function refresh_recipes()
    for i, recipe in ipairs(RECIPES) do
        local button = ui.find("Recipe" .. i)
        ui.set_text(button, i .. "   " .. recipe_text(recipe))
        ui.set_button_enabled(button, can_craft(recipe))
    end
end

local function craft(index)
    local recipe = RECIPES[index]
    if recipe == nil or not can_craft(recipe) then
        return
    end
    for item, count in pairs(recipe.needs) do
        take(item, count)
    end
    if not add(recipe.gives, recipe.count) then
        say("No room left in the hotbar")
    end
    stats.crafted = stats.crafted + recipe.count
    play("craft")
    refresh()
    refresh_recipes()
    store()
end

local function set_crafting(open)
    crafting = open
    ui.set_visible(hud.craft, open)
    if open then
        refresh_recipes()
    end
end

local function set_paused(on)
    paused = on
    time.set_paused(on)
    ui.set_visible(hud.pause, on)
    if on then
        set_crafting(false)
        ui.set_focus(ui.find("ResumeButton"))
    end
end

local function light_key(x, y, z)
    return string.format("%d %d %d", x, y, z)
end

local function remove_light(x, y, z)
    for _, id in ipairs(scene.find_entities("LanternLight")) do
        local lx, ly, lz = transform.get_position(id)
        if light_key(math.floor(lx), math.floor(ly), math.floor(lz)) == light_key(x, y, z) then
            scene.destroy_entity(id)
        end
    end
end

function on_create()
    hud.slots, hud.icons, hud.counts = {}, {}, {}
    for i = 1, SLOTS do
        hud.slots[i] = ui.find("Slot" .. i)
        hud.icons[i] = ui.find("SlotIcon" .. i)
        hud.counts[i] = ui.find("SlotCount" .. i)
    end
    hud.message = ui.find("Message")
    hud.item_name = ui.find("ItemName")
    hud.gems = ui.find("Gems")
    hud.clock = ui.find("Clock")
    hud.craft = ui.find("CraftPanel")
    hud.pause = ui.find("PausePanel")
    hud.victory = ui.find("VictoryPanel")
    hud.stats = ui.find("VictoryStats")
    restore()
    refresh()
    check_altar()
    last_hour = entity.get_time_of_day(sky) or 8
    music_for(last_hour)
    if stats.play_time == 0 then
        say("Bring the three diamonds of the isle to the altar")
    end
end

function on_update(dt)
    if finished then
        return
    end
    if input.is_action_just_pressed("pause") then
        set_paused(not paused)
    end
    if paused then
        return
    end
    stats.play_time = stats.play_time + dt
    if input.is_action_just_pressed("craft") then
        set_crafting(not crafting)
    end
    for i = 1, SLOTS do
        if input.is_action_just_pressed("slot_" .. i) then
            if crafting then
                craft(i)
            else
                choose(i)
            end
        end
    end
    if input.is_action_just_pressed("slot_next") then
        choose(selected + 1)
    elseif input.is_action_just_pressed("slot_previous") then
        choose(selected - 1)
    end
    -- One slot per wheel_delay: a free-spinning or smooth wheel sends many steps per notch.
    wheel_wait = math.max(0, wheel_wait - dt)
    local _, wheel = input.get_mouse_wheel()
    if wheel ~= 0 and not crafting and wheel_wait == 0 then
        choose(selected + (wheel < 0 and 1 or -1))
        wheel_wait = wheel_delay
    end

    local hours = entity.get_time_of_day(sky) or last_hour
    if hours < last_hour then
        stats.day = stats.day + 1
        say("Day " .. stats.day)
    elseif last_hour < 19 and hours >= 19 then
        say("Night falls on the isle")
    end
    last_hour = hours
    music_for(hours)
    ui.set_text(hud.clock, clock_text(hours))

    -- The sea around the isle ends at the edge of the world: the player turns back there.
    local x, y, z = transform.get_position(entity_id)
    local cx = math.max(1.5, math.min(island_size - 1.5, x))
    local cz = math.max(1.5, math.min(island_size - 1.5, z))
    if cx ~= x or cz ~= z then
        transform.set_position(entity_id, cx, y, cz)
    end

    message_left = message_left - dt
    if message_left <= 0 then
        ui.set_text(hud.message, "")
    end
    name_left = name_left - dt
    if name_left <= 0 then
        ui.set_text(hud.item_name, "")
    end
end

function on_block_broken(x, y, z, block)
    local name = voxel.get_block_name(world, block)
    stats.broken = stats.broken + 1
    if name == "lantern" then
        remove_light(x, y, z)
    end
    local item = DROPS[name]
    if item == nil then
        item = name
    end
    if item and ITEMS[item] then
        if not add(item, 1) then
            say("No room left in the hotbar")
        elseif item == "diamond" and name == "diamond_ore" then
            say("A diamond!")
            play("gem")
        end
    end
    play("break")
    refresh()
    check_altar()
    store()
end

function on_block_placed(x, y, z, block)
    stats.placed = stats.placed + 1
    local slot = slots[selected]
    if slot then
        take(slot.item, 1)
    end
    play("place")
    if voxel.get_block_name(world, block) == "lantern" then
        scene.spawn_prefab(lantern_prefab, x + 0.5, y + 0.5, z + 0.5)
        stats.lanterns = stats.lanterns + 1
    end
    refresh()
    check_altar()
    store()
end

function on_recipe_1_clicked()
    craft(1)
end

function on_recipe_2_clicked()
    craft(2)
end

function on_recipe_3_clicked()
    craft(3)
end

function on_resume_clicked()
    play("click")
    set_paused(false)
end

function on_save_clicked()
    store()
    save.save_game(1)
    say("Saved")
    set_paused(false)
end

function on_title_clicked()
    if not finished then
        store()
        save.save_game(1)
    end
    time.set_paused(false)
    scene.transition_to(title_scene, "fade_out", 0.4)
end
