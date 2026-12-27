-- Owlbear Depths: five floors drawn by PCG graphs, a fight turn by turn, the fog of the depths, a save at each stair.

properties = {
    { name = "dungeon", type = "entity", default = 0 },
    { name = "camera", type = "entity", default = 0 },
    { name = "seed", type = "int", default = 1234, min = 1, max = 999999 },
    { name = "hero_hp", type = "int", default = 24, min = 1, max = 99 },
    { name = "hero_attack", type = "int", default = 4, min = 1, max = 20 },
    { name = "hero_defence", type = "int", default = 1, min = 0, max = 20 },
    { name = "start_potions", type = "int", default = 1, min = 0, max = 9 },
    { name = "potion_heal", type = "int", default = 10, min = 1, max = 99 },
    { name = "hp_per_floor", type = "int", default = 4, min = 0, max = 20 },
    { name = "attack_per_floor", type = "int", default = 1, min = 0, max = 5 },
    { name = "defence_every", type = "int", default = 2, min = 1, max = 5 },
    { name = "sight", type = "int", default = 7, min = 2, max = 20 },
    { name = "safe_distance", type = "int", default = 6, min = 0, max = 30 },
    { name = "step_delay", type = "float", default = 0.16, min = 0.05, max = 1.0 },
    { name = "monster_table", type = "string", default = "tables/monsters.owltable" },
    { name = "floor_table", type = "string", default = "tables/floors.owltable" },
    { name = "monster_prefab", type = "string", default = "prefabs/monster.owlprefab" },
    { name = "item_prefab", type = "string", default = "prefabs/item.owlprefab" },
    { name = "strike_prefab", type = "string", default = "prefabs/strike.owlprefab" },
    { name = "title_scene", type = "string", default = "scenes/title.owl" },
    { name = "autoplay", type = "bool", default = false },
    { name = "autoplay_delay", type = "float", default = 0.1, min = 0.01, max = 1.0 },
}

-- Tiles of the tileset `tilesets/depths.owltileset`, frames of the sheet `textures/depths_sprites.png`.
local WALLS = { [2] = true, [7] = true, [9] = true, [14] = true }
local TILE = { stairs = 3, monster = 4, item = 5, room = 15, fog = 10, shade = 11 }
local FRAME = { hero = 0, potion = 7, gold = 8, sword = 9, shield = 10 }
local FLOORS = 5
local LOG_LINES = 3
local SPRITE_DEPTH = 0.2

local W, H, cell = 0, 0, 1
local grid = {}
local seen = {}
local fog = {}
local visible = {}
local hero = {}
local monsters = {}
local items = {}
local stairs = nil
local floor = 1
local run = nil
local stats = {}
local lines = {}
local hud = {}
local strikes = {}
local state = "play"
local held = -1
local track = ""
local auto_left = 0

local function index(x, y)
    return y * W + x + 1
end

local function tile(x, y)
    if x < 0 or y < 0 or x >= W or y >= H then
        return 2
    end
    return grid[index(x, y)]
end

local function walkable(x, y)
    return not WALLS[tile(x, y)]
end

local function world(x, y)
    return (x - (W - 1) * 0.5) * cell, ((H - 1) * 0.5 - y) * cell
end

local function play(name)
    if not autoplay then
        sound.play("sounds/sfx/" .. name .. ".wav")
    end
end

-- The demo of the title has no gameplay HUD: its widgets are absent.
local function set_text(id, text)
    if id ~= nil and id ~= 0 then
        ui.set_text(id, text)
    end
end

local function set_progress(id, value)
    if id ~= nil and id ~= 0 then
        ui.set_progress(id, value)
    end
end

local function say(text)
    table.insert(lines, 1, text)
    while #lines > LOG_LINES do
        table.remove(lines)
    end
    for i = 1, LOG_LINES do
        set_text(hud.log[i], lines[i] or "")
    end
end

local function monster_at(x, y)
    for _, m in ipairs(monsters) do
        if m.x == x and m.y == y then
            return m
        end
    end
    return nil
end

local function place(id, x, y)
    local wx, wy = world(x, y)
    transform.set_position(id, wx, wy, SPRITE_DEPTH)
end

-- Steps from a cell to every cell it reaches, through the cells `pass` lets through.
local function distances(sx, sy, pass)
    local dist = { [index(sx, sy)] = 0 }
    local queue, head = { { sx, sy } }, 1
    while head <= #queue do
        local x, y = queue[head][1], queue[head][2]
        head = head + 1
        local d = dist[index(x, y)]
        for _, step in ipairs({ { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } }) do
            local nx, ny = x + step[1], y + step[2]
            if nx >= 0 and ny >= 0 and nx < W and ny < H and dist[index(nx, ny)] == nil and pass(nx, ny) then
                dist[index(nx, ny)] = d + 1
                table.insert(queue, { nx, ny })
            end
        end
    end
    return dist
end

-- A wall between two cells hides the far one; the walls themselves are seen.
local function line_of_sight(x0, y0, x1, y1)
    local dx, dy = math.abs(x1 - x0), -math.abs(y1 - y0)
    local sx, sy = x0 < x1 and 1 or -1, y0 < y1 and 1 or -1
    local err = dx + dy
    local x, y = x0, y0
    while x ~= x1 or y ~= y1 do
        if (x ~= x0 or y ~= y0) and WALLS[tile(x, y)] then
            return false
        end
        local e2 = 2 * err
        if e2 >= dy then
            err = err + dy
            x = x + sx
        end
        if e2 <= dx then
            err = err + dx
            y = y + sy
        end
    end
    return true
end

local function update_view()
    visible = {}
    for y = math.max(0, hero.y - sight), math.min(H - 1, hero.y + sight) do
        for x = math.max(0, hero.x - sight), math.min(W - 1, hero.x + sight) do
            local dx, dy = x - hero.x, y - hero.y
            if dx * dx + dy * dy <= sight * sight and line_of_sight(hero.x, hero.y, x, y) then
                visible[index(x, y)] = true
                seen[index(x, y)] = true
            end
        end
    end
    for y = 0, H - 1 do
        for x = 0, W - 1 do
            local i = index(x, y)
            local wanted = visible[i] and -1 or (seen[i] and TILE.shade or TILE.fog)
            if fog[i] ~= wanted then
                fog[i] = wanted
                tilemap.set_cell(dungeon, 1, x, y, wanted, -1)
            end
        end
    end
    for _, m in ipairs(monsters) do
        entity.set_visible(m.id, visible[index(m.x, m.y)] == true)
    end
    for _, item in ipairs(items) do
        entity.set_visible(item.id, seen[index(item.x, item.y)] == true)
    end
    local cx, cy = world(hero.x, hero.y)
    local _, _, cz = transform.get_position(camera)
    transform.set_position(camera, cx, cy, cz)
end

local function refresh()
    gamestate.set("depths_floor", floor)
    gamestate.set("depths_turns", stats.turns)
    gamestate.set("depths_kills", stats.kills)
    gamestate.set("depths_hp", hero.hp)
    set_text(hud.hp, string.format("%d / %d", math.max(0, hero.hp), hero.max_hp))
    set_progress(hud.hp_bar, math.max(0, hero.hp) / hero.max_hp)
    set_text(hud.potions, tostring(hero.potions))
    set_text(hud.gold, tostring(hero.gold))
    set_text(hud.attack, tostring(hero.attack))
    set_text(hud.defence, tostring(hero.defence))
end

local function store()
    if autoplay then
        return
    end
    run.floor, run.hp, run.max_hp = floor, hero.hp, hero.max_hp
    run.attack, run.defence, run.potions, run.gold = hero.attack, hero.defence, hero.potions, hero.gold
    run.stats = stats
    gamestate.set("depths_run", run)
end

local function clear_floor()
    for _, tag in ipairs({ "Monster", "Item", "Strike" }) do
        for _, id in ipairs(scene.find_entities(tag)) do
            scene.destroy_entity(id)
        end
    end
    monsters, items, strikes, seen, fog = {}, {}, {}, {}, {}
    stairs = nil
end

local function shuffle(list)
    for i = #list, 2, -1 do
        local j = math.random(1, i)
        list[i], list[j] = list[j], list[i]
    end
end

local function spawn_monster(key, x, y)
    local row = datatable.get_row(monster_table, key)
    local id = scene.spawn_prefab(monster_prefab)
    entity.set_sprite_frame(id, row.frame)
    place(id, x, y)
    local m = { id = id, key = key, name = row.name, x = x, y = y, hp = row.hp, max_hp = row.hp,
                attack = row.attack, defence = row.defence, sight = row.sight, erratic = row.erratic, awake = false }
    table.insert(monsters, m)
    return m
end

local function spawn_item(kind, x, y, amount)
    local id = scene.spawn_prefab(item_prefab)
    entity.set_sprite_frame(id, FRAME[kind])
    place(id, x, y)
    table.insert(items, { id = id, kind = kind, x = x, y = y, amount = amount })
end

-- The monsters of a floor: the ones of the table whose floors include it.
local function roster()
    local keys = {}
    for _, key in ipairs(datatable.get_keys(monster_table)) do
        local row = datatable.get_row(monster_table, key)
        if row.first_floor <= floor and floor <= row.last_floor then
            table.insert(keys, key)
        end
    end
    return keys
end

local function generate_floor()
    clear_floor()
    local key = "floor_" .. floor
    local row = datatable.get_row(floor_table, key)
    math.randomseed(run.seed * 31 + floor)
    tilemap.generate(dungeon, row.graph, run.seed * 31 + floor, 0)
    W, H, cell = tilemap.get_size(dungeon)
    local markers = { monster = {}, item = {}, room = {} }
    for y = 0, H - 1 do
        for x = 0, W - 1 do
            local t = tilemap.get_cell(dungeon, 0, x, y)
            local kind = (t == TILE.monster and "monster") or (t == TILE.item and "item") or (t == TILE.room and "room")
            if kind then
                table.insert(markers[kind], { x, y })
                t = row.floor_tile
                tilemap.set_cell(dungeon, 0, x, y, t, -1)
            end
            grid[index(x, y)] = t
        end
    end
    local start = markers.room[1]
    if start == nil then
        for y = 0, H - 1 do
            for x = 0, W - 1 do
                if start == nil and walkable(x, y) then
                    start = { x, y }
                end
            end
        end
    end
    hero.x, hero.y = start[1], start[2]
    place(hero.id, hero.x, hero.y)
    local dist = distances(hero.x, hero.y, walkable)
    local far, far_d = start, -1
    for y = 0, H - 1 do
        for x = 0, W - 1 do
            local d = dist[index(x, y)]
            if d and d > far_d then
                far, far_d = { x, y }, d
            end
        end
    end
    if row.boss then
        local boss = spawn_monster("owlbear", far[1], far[2])
        boss.boss = true
    else
        stairs = { x = far[1], y = far[2] }
        grid[index(stairs.x, stairs.y)] = TILE.stairs
        tilemap.set_cell(dungeon, 0, stairs.x, stairs.y, TILE.stairs, -1)
    end
    local keys = roster()
    shuffle(markers.monster)
    local count = 0
    for _, spot in ipairs(markers.monster) do
        local d = dist[index(spot[1], spot[2])]
        if count < row.monsters and #keys > 0 and d and d >= safe_distance and not monster_at(spot[1], spot[2]) then
            spawn_monster(keys[math.random(1, #keys)], spot[1], spot[2])
            count = count + 1
        end
    end
    local armour = false
    for _, spot in ipairs(markers.item) do
        local d = dist[index(spot[1], spot[2])]
        if d and d > 0 then
            local roll = math.random(1, 100)
            if roll <= 8 and not armour then
                armour = true
                spawn_item(math.random(1, 2) == 1 and "sword" or "shield", spot[1], spot[2], 1)
            elseif roll <= 40 then
                spawn_item("potion", spot[1], spot[2], 1)
            else
                spawn_item("gold", spot[1], spot[2], math.random(3, 6) + floor * 2)
            end
        end
    end
    for y = 0, H - 1 do
        for x = 0, W - 1 do
            fog[index(x, y)] = TILE.fog
            tilemap.set_cell(dungeon, 1, x, y, TILE.fog, -1)
        end
    end
    if row.music ~= track then
        track = row.music
        sound.play_music(row.music, 1.5)
    end
    stats.deepest = math.max(stats.deepest, floor)
    set_text(hud.floor, string.format("%s  -  floor %d of %d", row.name, floor, FLOORS))
    say(row.boss and "A heavy breath shakes the dark..." or row.name)
    update_view()
    refresh()
    store()
end

local function new_run(run_seed)
    run = { seed = run_seed, floor = 1, hp = hero_hp, max_hp = hero_hp, attack = hero_attack, defence = hero_defence,
            potions = start_potions, gold = 0, stats = { turns = 0, kills = 0, potions = 0, deepest = 1 } }
end

local function load_run()
    floor = run.floor
    hero.hp, hero.max_hp, hero.attack, hero.defence = run.hp, run.max_hp, run.attack, run.defence
    hero.potions, hero.gold = run.potions, run.gold
    stats = run.stats
end

local function finish(won)
    state = won and "won" or "dead"
    gamestate.set("depths_result", state)
    if autoplay then
        auto_left = 2.0
        return
    end
    gamestate.remove("depths_run")
    save.delete_save(1)
    local best = settings.get("owlbear_depths_best_floor", 0)
    if stats.deepest > best then
        settings.set("owlbear_depths_best_floor", stats.deepest)
    end
    if won then
        settings.set("owlbear_depths_wins", settings.get("owlbear_depths_wins", 0) + 1)
        local fastest = settings.get("owlbear_depths_best_turns", 0)
        if fastest == 0 or stats.turns < fastest then
            settings.set("owlbear_depths_best_turns", stats.turns)
        end
    end
    settings.save()
    play(won and "victory" or "death")
    sound.stop_music(2.0)
    set_text(hud.end_title, won and "The Owlbear is slain" or "You fell in the depths")
    set_text(hud.end_stats, string.format(
            "Deepest floor  %d of %d\nTurns  %d\nMonsters slain  %d\nGold  %d\nPotions drunk  %d",
            stats.deepest, FLOORS, stats.turns, stats.kills, hero.gold, stats.potions))
    ui.set_visible(hud.end_panel, true)
    ui.set_focus(ui.find("EndButton"))
end

local function strike(x, y)
    local id = scene.spawn_prefab(strike_prefab)
    local wx, wy = world(x, y)
    transform.set_position(id, wx, wy, SPRITE_DEPTH + 0.1)
    table.insert(strikes, { id = id, left = 0.15 })
end

-- A blow of `attacker` on `target`: nine in ten hit, for the attack less the defence, at least one.
local function blow(attack, defence)
    if math.random(1, 10) == 1 then
        return 0
    end
    return math.max(1, attack + math.random(-1, 1) - defence)
end

local function hit_monster(m)
    local damage = blow(hero.attack, m.defence)
    strike(m.x, m.y)
    if damage == 0 then
        play("miss")
        say("You miss the " .. m.name)
        return
    end
    m.hp = m.hp - damage
    m.awake = true
    if m.hp > 0 then
        play("hit")
        say(string.format("You hit the %s (%d)", m.name, damage))
        return
    end
    play("kill")
    stats.kills = stats.kills + 1
    say("The " .. m.name .. " dies")
    scene.destroy_entity(m.id)
    for i, other in ipairs(monsters) do
        if other == m then
            table.remove(monsters, i)
            break
        end
    end
    if m.boss then
        finish(true)
    end
end

local function hit_hero(m)
    local damage = blow(m.attack, hero.defence)
    if damage == 0 then
        say("The " .. m.name .. " misses you")
        return
    end
    hero.hp = hero.hp - damage
    play("hurt")
    strike(hero.x, hero.y)
    say(string.format("The %s hits you (%d)", m.name, damage))
    if hero.hp <= 0 then
        finish(false)
    end
end

local function pick_up()
    for i, item in ipairs(items) do
        if item.x == hero.x and item.y == hero.y then
            if item.kind == "gold" then
                hero.gold = hero.gold + item.amount
                play("gold")
                say(string.format("%d gold", item.amount))
            elseif item.kind == "potion" then
                hero.potions = hero.potions + 1
                play("item")
                say("A potion of healing")
            elseif item.kind == "sword" then
                hero.attack = hero.attack + 1
                play("item")
                say("A sharper sword: attack " .. hero.attack)
            else
                hero.defence = hero.defence + 1
                play("item")
                say("A sturdier shield: defence " .. hero.defence)
            end
            scene.destroy_entity(item.id)
            table.remove(items, i)
            return
        end
    end
end

local function monsters_act()
    local dist = distances(hero.x, hero.y, walkable)
    for _, m in ipairs(monsters) do
        if state ~= "play" then
            return
        end
        local d = dist[index(m.x, m.y)]
        if not m.awake and visible[index(m.x, m.y)] and d and d <= m.sight then
            m.awake = true
            if m.boss then
                play("roar")
                say("The Owlbear roars!")
            end
        end
        if m.awake then
            if d == 1 then
                hit_hero(m)
            else
                local best, best_d = nil, d or 999
                local steps = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } }
                if m.erratic and math.random(1, 2) == 1 then
                    shuffle(steps)
                    best_d = 999
                end
                for _, step in ipairs(steps) do
                    local nx, ny = m.x + step[1], m.y + step[2]
                    local nd = dist[index(nx, ny)]
                    if nd and nd < best_d and walkable(nx, ny) and not monster_at(nx, ny)
                            and not (nx == hero.x and ny == hero.y) then
                        best, best_d = { nx, ny }, nd
                    end
                end
                if best then
                    m.x, m.y = best[1], best[2]
                    place(m.id, m.x, m.y)
                end
            end
        end
    end
end

local function end_turn()
    stats.turns = stats.turns + 1
    monsters_act()
    if state == "play" then
        update_view()
    end
    refresh()
end

local function act(dx, dy)
    local nx, ny = hero.x + dx, hero.y + dy
    local m = monster_at(nx, ny)
    if m then
        hit_monster(m)
    elseif walkable(nx, ny) then
        hero.x, hero.y = nx, ny
        place(hero.id, nx, ny)
        play("step")
        pick_up()
        if stairs and hero.x == stairs.x and hero.y == stairs.y then
            play("stairs")
            floor = floor + 1
            -- Each floor makes the hero stronger: more life, a harder blow, a thicker skin every few floors.
            hero.max_hp = hero.max_hp + hp_per_floor
            hero.hp = math.min(hero.max_hp, hero.hp + hp_per_floor * 2)
            hero.attack = hero.attack + attack_per_floor
            if (floor - 1) % defence_every == 0 then
                hero.defence = hero.defence + 1
            end
            generate_floor()
            if not autoplay then
                save.save_game(1)
            end
            return
        end
    else
        return
    end
    if state == "play" then
        end_turn()
    end
end

local function drink()
    if hero.potions == 0 then
        say("No potion left")
        return
    end
    if hero.hp >= hero.max_hp then
        say("You are not hurt")
        return
    end
    hero.potions = hero.potions - 1
    hero.hp = math.min(hero.max_hp, hero.hp + potion_heal)
    stats.potions = stats.potions + 1
    play("drink")
    say("You drink a potion")
    end_turn()
end

local function set_paused(on)
    state = on and "paused" or "play"
    time.set_paused(on)
    ui.set_visible(hud.pause, on)
    if on then
        ui.set_focus(ui.find("ResumeButton"))
    end
end

-- The demo of the title: the hero drinks when hurt, fights what it sees, takes what it saw, then explores, then descends.
local function nearest(dist, candidates)
    local best, best_d = nil, math.huge
    for _, c in ipairs(candidates) do
        local d = dist[index(c.x, c.y)]
        if d and d < best_d then
            best, best_d = c, d
        end
    end
    return best
end

local function auto_turn()
    if hero.hp <= hero.max_hp * 0.4 and hero.potions > 0 then
        drink()
        return
    end
    local open = function(x, y)
        return walkable(x, y)
    end
    local dist = distances(hero.x, hero.y, open)
    local seen_monsters, seen_items, unknown = {}, {}, {}
    for _, m in ipairs(monsters) do
        if visible[index(m.x, m.y)] then
            table.insert(seen_monsters, m)
        end
    end
    for _, item in ipairs(items) do
        if seen[index(item.x, item.y)] then
            table.insert(seen_items, item)
        end
    end
    local target = nearest(dist, seen_monsters) or nearest(dist, seen_items)
    if target == nil and stairs and seen[index(stairs.x, stairs.y)] then
        target = stairs
    end
    if target == nil then
        for y = 0, H - 1 do
            for x = 0, W - 1 do
                if not seen[index(x, y)] and walkable(x, y) then
                    table.insert(unknown, { x = x, y = y })
                end
            end
        end
        target = nearest(dist, unknown) or stairs or nearest(dist, monsters)
    end
    if target == nil then
        say("You wait")
        end_turn()
        return
    end
    local back = distances(target.x, target.y, open)
    local best, best_d = nil, back[index(hero.x, hero.y)] or math.huge
    for _, step in ipairs({ { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } }) do
        local d = back[index(hero.x + step[1], hero.y + step[2])]
        if d and d < best_d then
            best, best_d = step, d
        end
    end
    if best then
        act(best[1], best[2])
    else
        end_turn()
    end
end

function on_create()
    hud.hp, hud.hp_bar = ui.find("HpText"), ui.find("HpBar")
    hud.potions, hud.gold = ui.find("PotionText"), ui.find("GoldText")
    hud.attack, hud.defence = ui.find("AttackText"), ui.find("DefenceText")
    hud.floor = ui.find("FloorText")
    hud.log = {}
    for i = 1, LOG_LINES do
        hud.log[i] = ui.find("Log" .. i)
    end
    hud.pause, hud.end_panel = ui.find("PausePanel"), ui.find("EndPanel")
    hud.end_title, hud.end_stats = ui.find("EndTitle"), ui.find("EndStats")
    hero.id = entity_id
    entity.set_sprite_frame(hero.id, FRAME.hero)
    run = not autoplay and gamestate.get("depths_run") or nil
    if run == nil then
        new_run(autoplay and seed or gamestate.get("depths_new_seed", seed))
        gamestate.remove("depths_new_seed")
    end
    load_run()
    generate_floor()
    if floor == 1 and stats.turns == 0 then
        say("Slay the Owlbear at the bottom of the depths")
    end
end

function on_update(dt)
    for i = #strikes, 1, -1 do
        strikes[i].left = strikes[i].left - dt
        if strikes[i].left <= 0 then
            scene.destroy_entity(strikes[i].id)
            table.remove(strikes, i)
        end
    end
    if autoplay then
        auto_left = auto_left - dt
        if auto_left > 0 then
            return
        end
        auto_left = autoplay_delay
        if state ~= "play" then
            state = "play"
            new_run(math.random(1, 999999))
            load_run()
            generate_floor()
        else
            auto_turn()
        end
        return
    end
    if state == "won" or state == "dead" then
        return
    end
    if input.is_action_just_pressed("pause") then
        set_paused(state ~= "paused")
    end
    if state ~= "play" then
        return
    end
    local mx, my = input.get_action_vector("move")
    local dx, dy = 0, 0
    if math.abs(mx) >= math.abs(my) and math.abs(mx) > 0.5 then
        dx = mx > 0 and 1 or -1
    elseif math.abs(my) > 0.5 then
        dy = my > 0 and 1 or -1
    end
    -- A press steps at once; held, the hero walks on after a longer first pause.
    if dx == 0 and dy == 0 then
        held = -1
    elseif held < 0 then
        held = step_delay * 2
        act(dx, dy)
    else
        held = held - dt
        if held <= 0 then
            held = step_delay
            act(dx, dy)
        end
    end
    if input.is_action_just_pressed("wait") then
        say("You wait")
        end_turn()
    elseif input.is_action_just_pressed("drink") then
        drink()
    end
end

function on_resume_clicked()
    play("click")
    set_paused(false)
end

-- The save holds the hero as the floor began: the floor starts again on Continue.
function on_save_quit_clicked()
    play("click")
    save.save_game(1)
    time.set_paused(false)
    scene.transition_to(title_scene, "fade_out", 0.4)
end

function on_end_clicked()
    play("click")
    time.set_paused(false)
    scene.transition_to(title_scene, "fade_out", 0.5)
end
