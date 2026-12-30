-- Settings menu controller.
-- Demonstrates: settings.get/set/save/load/apply/reset/reset_all, tr / locale.set_language (localisation.yml),
--               ui.set_text, ui.set_slider_value, ui.get_slider_value,
--               ui.get_focus, UiFocus callback, input.is_action_just_pressed("ui_cancel"),
--               the accessibility settings (color_blind_mode, reduced_motion, subtitles) and ui.show_subtitle,
--               the display settings (vsync, frame_rate_limit, present_mode, background_frame_rate_limit,
--               brightness, sound_max_voices) applied by settings.apply, settings.get_quality / set_quality (anisotropy),
--               settings.get_quality_preset / set_quality_preset (graphics quality),
--               scene.transition_to (engine-driven scene-load orchestration),
--               the controls row: input.get_action_names / get_binding_count / get_binding_label / start_rebind /
--               cancel_rebind / is_rebinding / reset_bindings (the player's bindings are kept between runs, Reset
--               Defaults gives back the game's own).

properties = {
    { name = "ui_scale_min", type = "float", default = 0.75, min = 0.1 },
    { name = "ui_scale_max", type = "float", default = 2.0, min = 0.1 },
}

local vol_label_id = 0
local speed_label_id = 0
local vol_slider_id = 0
local speed_slider_id = 0
local ui_scale_label_id = 0
local ui_scale_slider_id = 0
local color_blind_id = 0
local reduced_motion_id = 0
local subtitles_id = 0
local quality_id = 0
local vsync_id = 0
local frame_rate_id = 0
local present_mode_id = 0
local anisotropy_id = 0
local brightness_id = 0
local background_frame_rate_id = 0
local voices_id = 0

-- The frame rate limits the Frame Rate button cycles, 0 for none.
local frame_rate_limits = { 0, 30, 60, 120, 144 }

-- The values the buttons of the advanced display row cycle.
local present_modes = { "auto", "fifo", "mailbox", "immediate" }
local anisotropy_levels = { 1, 2, 4, 8, 16 }
local brightness_levels = { 0.8, 1.0, 1.2 }
local background_frame_rate_limits = { 0, 15, 30 }
local voice_budgets = { 16, 32, 64 }

-- The graphics quality presets the Graphics button cycles.
local quality_presets = { "low", "medium", "high", "ultra" }

local controls_action_id = 0
local controls_input_id = 0
local controls_next_id = 0
local controls_actions = {}
local controls_action = 1
local controls_binding = 1
local was_rebinding = false

-- The colour vision corrections of the `color_blind_mode` built-in setting, in the order the button cycles them.
local color_blind_modes = { "none", "protanopia", "deuteranopia", "tritanopia" }

local function on_off(flag)
    return flag and tr("settings.on") or tr("settings.off")
end

local function update_accessibility_labels()
    if color_blind_id ~= 0 then
        local mode = settings.get("color_blind_mode", "none")
        ui.set_text(color_blind_id, string.format(tr("settings.color_blind"), tr("settings.color_blind." .. mode)))
    end
    if reduced_motion_id ~= 0 then
        ui.set_text(reduced_motion_id, string.format(tr("settings.reduced_motion"), on_off(settings.get("reduced_motion", false))))
    end
    if subtitles_id ~= 0 then
        ui.set_text(subtitles_id, string.format(tr("settings.subtitles"), on_off(settings.get("subtitles", true))))
    end
end

-- Position of a value in a list, 0 when absent.
local function index_of(list, value)
    for index, item in ipairs(list) do
        if item == value then
            return index
        end
    end
    return 0
end

-- The value after `current` in `list`, wrapping; the first one when `current` is not listed.
local function next_in(list, current)
    return list[index_of(list, current) % #list + 1]
end

local function update_display_labels()
    if quality_id ~= 0 then
        local preset = settings.get_quality_preset()
        ui.set_text(quality_id, string.format(tr("settings.quality"), tr("settings.quality." .. preset)))
    end
    if vsync_id ~= 0 then
        ui.set_text(vsync_id, string.format(tr("settings.vsync"), on_off(settings.get("vsync", true))))
    end
    if frame_rate_id ~= 0 then
        local limit = settings.get("frame_rate_limit", 0)
        local shown = limit > 0 and tostring(limit) or tr("settings.frame_rate_unlimited")
        ui.set_text(frame_rate_id, string.format(tr("settings.frame_rate"), shown))
    end
    if present_mode_id ~= 0 then
        local mode = settings.get("present_mode", "auto")
        ui.set_text(present_mode_id, string.format(tr("settings.present_mode"), tr("settings.present_mode." .. mode)))
        gamestate.set("settings_present_mode", index_of(present_modes, mode))
    end
    if anisotropy_id ~= 0 then
        local level = settings.get_quality("anisotropy")
        ui.set_text(anisotropy_id, string.format(tr("settings.anisotropy"), level))
        gamestate.set("settings_anisotropy", level)
    end
    if brightness_id ~= 0 then
        local value = settings.get("brightness", 1.0)
        ui.set_text(brightness_id, string.format(tr("settings.brightness"), value))
        gamestate.set("settings_brightness", value)
    end
    if background_frame_rate_id ~= 0 then
        local limit = settings.get("background_frame_rate_limit", 0)
        local shown = limit > 0 and tostring(limit) or tr("settings.frame_rate_unlimited")
        ui.set_text(background_frame_rate_id, string.format(tr("settings.background_frame_rate"), shown))
        gamestate.set("settings_background_frame_rate", limit)
    end
    if voices_id ~= 0 then
        local voices = settings.get("sound_max_voices", 32)
        ui.set_text(voices_id, string.format(tr("settings.voices"), voices))
        gamestate.set("settings_voices", voices)
    end
end

-- Volume of each mixer bus but Master: the `volume_<bus>` built-in setting, its slider and its label.
local bus_volumes = {
    { setting = "volume_music", slider = "MusicVolSlider", label = "MusicVolLabel", text = "settings.volume_music", default = 0.8 },
    { setting = "volume_sfx", slider = "SfxVolSlider", label = "SfxVolLabel", text = "settings.volume_sfx", default = 1.0 },
    { setting = "volume_ambient", slider = "AmbientVolSlider", label = "AmbientVolLabel", text = "settings.volume_ambient", default = 1.0 },
    { setting = "volume_voice", slider = "VoiceVolSlider", label = "VoiceVolLabel", text = "settings.volume_voice", default = 1.0 },
}

local function update_bus_label(bus)
    if bus.label_id ~= 0 then
        local value = settings.get(bus.setting, bus.default)
        ui.set_text(bus.label_id, string.format(tr(bus.text), math.floor(value * 100 + 0.5)))
    end
end

local function reset_bus_sliders()
    for _, bus in ipairs(bus_volumes) do
        if bus.slider_id ~= 0 then
            ui.set_slider_value(bus.slider_id, settings.get(bus.setting, bus.default))
        end
    end
end

local function set_bus_volume(index)
    local bus = bus_volumes[index]
    settings.set(bus.setting, _slider_value or bus.default)
    settings.apply()
    update_bus_label(bus)
end

-- Interface size: the `ui_scale` built-in setting scales every HUD in game, 0.75 to 2 times.
function on_create()
    log.info("Settings menu loaded")
    controls_action_id = scene.find_entity("ControlsActionButton")
    controls_input_id = scene.find_entity("ControlsInputButton")
    controls_next_id = scene.find_entity("ControlsNextButton")
    for _, name in ipairs(input.get_action_names()) do
        if string.sub(name, 1, 3) ~= "ui_" then
            controls_actions[#controls_actions + 1] = name
        end
    end
    ui.transition_fade_in(0.5)

    -- Find UI entities.
    vol_label_id = scene.find_entity("MasterVolLabel")
    speed_label_id = scene.find_entity("PlayerSpeedLabel")
    vol_slider_id = scene.find_entity("MasterVolSlider")
    speed_slider_id = scene.find_entity("PlayerSpeedSlider")
    ui_scale_label_id = scene.find_entity("UiScaleLabel")
    ui_scale_slider_id = scene.find_entity("UiScaleSlider")
    color_blind_id = scene.find_entity("ColorBlindButton")
    reduced_motion_id = scene.find_entity("ReducedMotionButton")
    subtitles_id = scene.find_entity("SubtitlesButton")
    quality_id = scene.find_entity("QualityButton")
    vsync_id = scene.find_entity("VsyncButton")
    frame_rate_id = scene.find_entity("FrameRateButton")
    present_mode_id = scene.find_entity("PresentModeButton")
    anisotropy_id = scene.find_entity("AnisotropyButton")
    brightness_id = scene.find_entity("BrightnessButton")
    background_frame_rate_id = scene.find_entity("BackgroundFrameRateButton")
    voices_id = scene.find_entity("VoicesButton")
    for _, bus in ipairs(bus_volumes) do
        bus.slider_id = scene.find_entity(bus.slider)
        bus.label_id = scene.find_entity(bus.label)
    end
    reset_bus_sliders()
    if ui_scale_slider_id ~= 0 then
        local scale = settings.get("ui_scale", 1.0)
        ui.set_slider_value(ui_scale_slider_id, (scale - ui_scale_min) / (ui_scale_max - ui_scale_min))
    end

    -- Initialize slider positions from current settings values.
    local vol = settings.get("volume_master", 1.0)
    local speed = settings.get("player_speed", 8.0)

    if vol_slider_id ~= 0 then
        ui.set_slider_value(vol_slider_id, vol)
    end
    if speed_slider_id ~= 0 then
        -- Speed range 2..20 mapped to 0..1
        ui.set_slider_value(speed_slider_id, (speed - 2.0) / 18.0)
    end

    update_labels()
end

-- Controls row: the action, one of its inputs (or a new one), the label of the rebind button.
function update_controls_labels()
    local action = controls_actions[controls_action]
    if action == nil then
        return
    end
    if controls_action_id ~= 0 then
        ui.set_text(controls_action_id, string.format(tr("settings.controls_action"), action))
    end
    gamestate.set("controls_action", action)
    gamestate.set("controls_input", input.get_binding_label(action, controls_binding))
    if controls_input_id ~= 0 then
        local count = input.get_binding_count(action)
        if input.is_rebinding() then
            ui.set_text(controls_input_id, tr("settings.controls_press"))
        elseif controls_binding > count then
            ui.set_text(controls_input_id, tr("settings.controls_new_input"))
        else
            ui.set_text(controls_input_id, string.format(tr("settings.controls_input"), controls_binding,
                input.get_binding_label(action, controls_binding)))
        end
    end
    if controls_next_id ~= 0 then
        ui.set_text(controls_next_id, tr("settings.controls_next"))
    end
end

-- Action button: the next action of the game, other than the menu ones.
function on_controls_action_clicked()
    input.cancel_rebind()
    controls_action = controls_action % math.max(#controls_actions, 1) + 1
    controls_binding = 1
    update_controls_labels()
end

-- Next input button: the next input of the action, then one more to add.
function on_controls_input_clicked()
    local action = controls_actions[controls_action]
    if action == nil then
        return
    end
    input.cancel_rebind()
    controls_binding = controls_binding % (input.get_binding_count(action) + 1) + 1
    update_controls_labels()
end

-- Input button: the next key, mouse button or pad input given replaces the input shown; Escape cancels.
function on_controls_rebind_clicked()
    local action = controls_actions[controls_action]
    if action == nil then
        return
    end
    if input.is_rebinding() then
        input.cancel_rebind()
    else
        input.start_rebind(action, controls_binding)
    end
    update_controls_labels()
end

function update_labels()
    local vol = settings.get("volume_master", 1.0)
    local speed = settings.get("player_speed", 8.0)

    if vol_label_id ~= 0 then
        ui.set_text(vol_label_id, string.format(tr("settings.volume"), math.floor(vol * 100)))
    end
    if speed_label_id ~= 0 then
        ui.set_text(speed_label_id, string.format(tr("settings.speed"), speed))
    end
    if ui_scale_label_id ~= 0 then
        ui.set_text(ui_scale_label_id, string.format(tr("settings.ui_scale"), math.floor(settings.get("ui_scale", 1.0) * 100 + 0.5)))
    end
    for _, bus in ipairs(bus_volumes) do
        update_bus_label(bus)
    end
    update_accessibility_labels()
    update_display_labels()
    update_controls_labels()
end

-- Colours button: the next colour vision correction, applied to the whole frame at once.
function on_color_blind_clicked()
    local current = settings.get("color_blind_mode", "none")
    local next_mode = color_blind_modes[1]
    for index, mode in ipairs(color_blind_modes) do
        if mode == current then
            next_mode = color_blind_modes[index % #color_blind_modes + 1]
            break
        end
    end
    settings.set("color_blind_mode", next_mode)
    update_accessibility_labels()
end

-- Reduced motion button: no camera shake, no motion blur, a still film grain, transitions as fades.
function on_reduced_motion_clicked()
    settings.set("reduced_motion", not settings.get("reduced_motion", false))
    settings.apply()
    update_accessibility_labels()
end

-- Subtitles button: a sample line shows them when they are turned on.
function on_subtitles_clicked()
    local shown = not settings.get("subtitles", true)
    settings.set("subtitles", shown)
    if shown then
        ui.show_subtitle(tr("settings.subtitle_sample"), 3)
    else
        ui.clear_subtitles()
    end
    update_accessibility_labels()
end

-- Graphics button: the next quality preset, applied to the renderer at once (a custom quality goes back to low).
function on_quality_clicked()
    local current = settings.get_quality_preset()
    local next_preset = quality_presets[1]
    for index, preset in ipairs(quality_presets) do
        if preset == current then
            next_preset = quality_presets[index % #quality_presets + 1]
            break
        end
    end
    settings.set_quality_preset(next_preset)
    update_display_labels()
end

-- VSync button: the window waits for the screen refresh, or presents at once.
function on_vsync_clicked()
    settings.set("vsync", not settings.get("vsync", true))
    settings.apply()
    update_display_labels()
end

-- Frame Rate button: the next frame rate limit, applied to the window at once.
function on_frame_rate_clicked()
    local current = settings.get("frame_rate_limit", 0)
    local next_limit = frame_rate_limits[1]
    for index, limit in ipairs(frame_rate_limits) do
        if limit == current then
            next_limit = frame_rate_limits[index % #frame_rate_limits + 1]
            break
        end
    end
    settings.set("frame_rate_limit", next_limit)
    settings.apply()
    update_display_labels()
end

-- Present Mode button: the next swap chain present mode (the display falls back towards fifo when it lacks one).
function on_present_mode_clicked()
    settings.set("present_mode", next_in(present_modes, settings.get("present_mode", "auto")))
    settings.apply()
    update_display_labels()
end

-- Anisotropy button: the next anisotropic filtering level of the textures.
function on_anisotropy_clicked()
    settings.set_quality("anisotropy", next_in(anisotropy_levels, settings.get_quality("anisotropy")))
    update_display_labels()
end

-- Brightness button: the next brightness of the world, the HUD keeping its colours.
function on_brightness_clicked()
    local current = settings.get("brightness", 1.0)
    local index = 0
    for i, level in ipairs(brightness_levels) do
        if math.abs(level - current) < 0.01 then
            index = i
        end
    end
    settings.set("brightness", brightness_levels[index % #brightness_levels + 1])
    settings.apply()
    update_display_labels()
end

-- Background button: the frame rate cap of the window out of focus.
function on_background_frame_rate_clicked()
    settings.set("background_frame_rate_limit", next_in(background_frame_rate_limits, settings.get("background_frame_rate_limit", 0)))
    settings.apply()
    update_display_labels()
end

-- Voices button: the next budget of sounds played through a real source.
function on_voices_clicked()
    settings.set("sound_max_voices", next_in(voice_budgets, settings.get("sound_max_voices", 32)))
    settings.apply()
    update_display_labels()
end

local leaving = false

function on_update(dt)
    -- The captured input shows in the row once the rebinding is over.
    local rebinding = input.is_rebinding()
    gamestate.set("controls_rebinding", rebinding)
    local rebind_ended = was_rebinding and not rebinding
    if rebind_ended then
        update_controls_labels()
    end
    was_rebinding = rebinding
    -- Scene-to-scene handoffs are driven by `scene.transition_to`; the only
    -- per-frame work is the gamepad / keyboard "back": ui_cancel (Esc, B), not the Esc that ends a rebinding.
    if not leaving and not rebinding and not rebind_ended and input.is_action_just_pressed("ui_cancel") then
        leaving = true
        go_back()
    end
end

-- Focus callback (UiFocus.onFocusCallback): the keyboard / gamepad focus moved
-- onto a slider; `_focused_entity` is its id, ui.get_focus() the current one.
function on_slider_focused()
    log.trace("Slider focused: " .. ui.get_focus() .. " (" .. entity.get_name(_focused_entity) .. ")")
end

function on_destroy()
end

-- Slider callback: master volume changed (value 0..1).
function on_master_vol_changed()
    local value = _slider_value or 1.0
    settings.set("volume_master", value)
    settings.apply()
    if vol_label_id ~= 0 then
        ui.set_text(vol_label_id, string.format(tr("settings.volume"), math.floor(value * 100)))
    end
end

-- Slider callbacks: volume of a mixer bus changed (value 0..1), heard at once.
function on_music_vol_changed() set_bus_volume(1) end
function on_sfx_vol_changed() set_bus_volume(2) end
function on_ambient_vol_changed() set_bus_volume(3) end
function on_voice_vol_changed() set_bus_volume(4) end

-- Slider callback: player speed changed (value 0..1, mapped to 2..20).
function on_speed_changed()
    local value = _slider_value or 0.5
    local speed = 2.0 + value * 18.0
    settings.set("player_speed", speed)
    if speed_label_id ~= 0 then
        ui.set_text(speed_label_id, string.format(tr("settings.speed"), speed))
    end
end

-- Slider callback: interface size changed (value 0..1, mapped to ui_scale_min..ui_scale_max), seen at once.
function on_ui_scale_changed()
    local value = _slider_value or 0.4
    local scale = ui_scale_min + value * (ui_scale_max - ui_scale_min)
    settings.set("ui_scale", scale)
    if ui_scale_label_id ~= 0 then
        ui.set_text(ui_scale_label_id, string.format(tr("settings.ui_scale"), math.floor(scale * 100 + 0.5)))
    end
end

-- Language button: the next language of localisation.yml; the texts with a text key follow at once.
function on_language_clicked()
    local languages = locale.get_languages()
    local current = locale.get_language()
    for index, language in ipairs(languages) do
        if language.code == current then
            locale.set_language(languages[index % #languages + 1].code)
            break
        end
    end
    update_labels()
end

-- Reset button: restore all settings to game_settings.yml defaults.
function on_reset_clicked()
    log.info("Resetting all settings to defaults")
    -- Reset individual keys first (demonstrates settings.reset per-key)
    settings.reset("volume_master")
    settings.reset("player_speed")
    -- Then full reset for any remaining keys
    settings.reset_all()
    settings.load()
    settings.apply()
    input.reset_bindings()
    controls_binding = 1

    -- Re-read values and update sliders + labels.
    local vol = settings.get("volume_master", 1.0)
    local speed = settings.get("player_speed", 8.0)

    if vol_slider_id ~= 0 then
        ui.set_slider_value(vol_slider_id, vol)
    end
    if speed_slider_id ~= 0 then
        ui.set_slider_value(speed_slider_id, (speed - 2.0) / 18.0)
    end
    reset_bus_sliders()

    update_labels()
end

-- Back button: save and return to main menu.
function go_back()
    settings.save()
    log.info("Settings saved")
    scene.transition_to("scenes/main_menu.owl", "fade_out", 0.3)
end
