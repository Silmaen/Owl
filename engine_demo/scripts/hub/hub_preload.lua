-- Loads the planet walk on the workers while the hub keeps playing, so that its door opens it without a stop: the
-- terrain height map of the planet is built before the player gets there. The frames the hub played until it is ready
-- and the moment it is go to the game state, where a scenario reads them.
-- The subspaces door keeps the hub in memory (`keep_hub`): coming back resumes this script, its `returns` counter as it
-- was left, while `on_create` runs only when the hub is loaded (`hub_starts`).
-- Demonstrates: scene.preload, scene.get_load_progress, on_scene_resume.
properties = {
	{ name = "scene_path", type = "string", default = "scenes/planet_walk.owl" },
}

local ready = false
local returns = 0

function on_create()
	gamestate.set("hub_starts", gamestate.get("hub_starts", 0) + 1)
	gamestate.set("hub_returns", returns)
	gamestate.set("preload_frames", 0)
	gamestate.set("preload_ready", 0)
	scene.preload(scene_path)
end

-- The scene visited meanwhile took the place of the preload.
function on_scene_resume()
	returns = returns + 1
	gamestate.set("hub_returns", returns)
	scene.preload(scene_path)
end

function on_update(_dt)
	if ready then
		return
	end
	-- Every frame of the hub up to the one that finds the level ready: frames keep coming while it loads.
	gamestate.set("preload_frames", gamestate.get("preload_frames") + 1)
	if scene.get_load_progress() < 1 then
		return
	end
	ready = true
	gamestate.set("preload_ready", 1)
end
