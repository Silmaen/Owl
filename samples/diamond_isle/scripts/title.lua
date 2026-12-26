-- Diamond Isle title: the camera circles the isle; new game, continue and quit.

properties = {
    { name = "camera", type = "entity", default = 0 },
    { name = "centre", type = "vec3", default = { 48, 22, 48 } },
    { name = "radius", type = "float", default = 46.0, min = 5.0, max = 200.0 },
    { name = "turn_speed", type = "float", default = 0.06, min = 0.0, max = 2.0 },
    { name = "game_scene", type = "string", default = "scenes/main.owl" },
}

local angle = 0.6
local VOLUMES = { "master", "music", "sfx" }

local function slider(key)
    return ui.find(string.upper(string.sub(key, 1, 1)) .. string.sub(key, 2) .. "Slider")
end

local function set_volume(key)
    settings.set("volume_" .. key, ui.get_slider_value(slider(key)))
    settings.apply()
end

local function duration(seconds)
    return string.format("%d min %02d s", math.floor(seconds / 60), math.floor(seconds % 60))
end

function on_create()
    local continue = ui.find("ContinueButton")
    ui.set_button_enabled(continue, save.has_save(1))
    ui.set_focus(save.has_save(1) and continue or ui.find("NewGameButton"))
    local best = settings.get("diamond_isle_best", 0)
    ui.set_text(ui.find("BestText"), best > 0 and ("Best time  " .. duration(best)) or "")
    for _, key in ipairs(VOLUMES) do
        ui.set_slider_value(slider(key), settings.get("volume_" .. key, 1.0))
    end
    sound.play_music("sounds/music/day.wav", 1.0)
end

function on_update(dt)
    angle = angle + turn_speed * dt
    local x = centre.x + math.sin(angle) * radius
    local z = centre.z + math.cos(angle) * radius
    transform.set_position(camera, x, centre.y + 14, z)
    transform.set_rotation(camera, -0.32, angle, 0)
end

function on_new_game_clicked()
    gamestate.clear()
    save.delete_save(1)
    scene.transition_to(game_scene, "fade_out", 0.5)
end

function on_continue_clicked()
    if save.has_save(1) then
        save.load_game(1)
    end
end

function on_settings_clicked()
    sound.play("sounds/sfx/click.wav")
    ui.set_visible(ui.find("SettingsWindow"), true)
    ui.set_focus(slider("master"))
end

function on_back_clicked()
    settings.save()
    sound.play("sounds/sfx/click.wav")
    ui.set_visible(ui.find("SettingsWindow"), false)
    ui.set_focus(ui.find("SettingsButton"))
end

function on_master_changed()
    set_volume("master")
end

function on_music_changed()
    set_volume("music")
end

function on_sfx_changed()
    set_volume("sfx")
end

function on_quit_clicked()
    scene.quit()
end
