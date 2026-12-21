-- The loading screen of the hub doors: its bar follows the load of the next scene and its label counts the dots while
-- it loads.
-- Demonstrates: a `.owlhud` loading screen (the `LoadingScreen` of a scene), scene.get_load_progress.
properties = {
	{ name = "bar", type = "string", default = "LoadingBar" },
	{ name = "label", type = "string", default = "LoadingLabel" },
}

local barId
local labelId
local elapsed = 0

function on_create()
	barId = ui.find(bar)
	labelId = ui.find(label)
end

function on_update(dt)
	elapsed = elapsed + dt
	if barId then
		ui.set_progress(barId, scene.get_load_progress())
	end
	if labelId then
		ui.set_text(labelId, "Loading" .. string.rep(".", math.floor(elapsed * 3) % 4))
	end
end
