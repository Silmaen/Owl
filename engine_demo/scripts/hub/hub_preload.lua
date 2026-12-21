-- Loads the planet walk on the workers while the hub keeps playing, so that its door opens it without a stop: the
-- terrain height map of the planet is built before the player gets there. The frames the hub played until it is ready
-- and the moment it is go to the game state, where a scenario reads them.
-- Demonstrates: scene.preload, scene.get_load_progress.
properties = {
	{ name = "scene_path", type = "string", default = "scenes/planet_walk.owl" },
}

local ready = false

function on_create()
	gamestate.set("preload_frames", 0)
	gamestate.set("preload_ready", 0)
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
