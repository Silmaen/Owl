-- Owlbear Depths title, over a run the hero plays alone: a new run, continue, the settings, quit.

properties = {
    { name = "game_scene", type = "string", default = "scenes/main.owl" },
}

local VOLUMES = { "master", "music", "sfx" }

local function slider(key)
    return ui.find(string.upper(string.sub(key, 1, 1)) .. string.sub(key, 2) .. "Slider")
end

local function set_volume(key)
    settings.set("volume_" .. key, ui.get_slider_value(slider(key)))
    settings.apply()
end

function on_create()
    local continue = ui.find("ContinueButton")
    ui.set_button_enabled(continue, save.has_save(1))
    ui.set_focus(save.has_save(1) and continue or ui.find("NewRunButton"))
    local floor = settings.get("owlbear_depths_best_floor", 0)
    local wins = settings.get("owlbear_depths_wins", 0)
    local best = ""
    if wins > 0 then
        best = string.format("Owlbears slain  %d     Fewest turns  %d", wins,
                settings.get("owlbear_depths_best_turns", 0))
    elseif floor > 0 then
        best = string.format("Deepest floor  %d of 5", floor)
    end
    ui.set_text(ui.find("BestText"), best)
    for _, key in ipairs(VOLUMES) do
        ui.set_slider_value(slider(key), settings.get("volume_" .. key, 1.0))
    end
end

function on_new_run_clicked()
    sound.play("sounds/sfx/click.wav")
    gamestate.clear()
    save.delete_save(1)
    gamestate.set("depths_new_seed", math.random(1, 999999))
    scene.transition_to(game_scene, "fade_out", 0.5)
end

function on_continue_clicked()
    if save.has_save(1) then
        sound.play("sounds/sfx/click.wav")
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
