-- The players of the pigeon loft match see each other in the hub: once the match plays, the host spawns one avatar per
-- player, the owner of an avatar moves it with its own hero and hides it, every other machine shows it where it walks.
properties = {
	{ name = "avatar_prefab", type = "string", default = "prefabs/net_avatar.owlprefab" },
}

local prefab = "prefabs/net_avatar.owlprefab"
local hero = 0
-- Host: the avatar of each player id.
local spawned = {}
-- Host: whether the match plays and the avatars are spawned.
local hosting = false

function on_create()
	prefab = avatar_prefab
	hero = scene.find_entity("Player")
end

local function spawnFor(player)
	if spawned[player] ~= nil or hero == 0 then
		return
	end
	local x, y, z = transform.get_position(hero)
	local avatar = scene.spawn_prefab(prefab, x, y, z)
	if avatar == 0 then
		return
	end
	net.set_owner(avatar, player)
	spawned[player] = avatar
end

local function despawnAll()
	for _, avatar in pairs(spawned) do
		scene.destroy_entity(avatar)
	end
	spawned = {}
	for _, avatar in ipairs(scene.find_entities("NetAvatar")) do
		scene.destroy_entity(avatar)
	end
end

function on_player_leave(player)
	local avatar = spawned[player]
	if avatar ~= nil then
		scene.destroy_entity(avatar)
		spawned[player] = nil
	end
end

function on_disconnected(reason)
	despawnAll()
	hosting = false
end

function on_update(dt)
	local isHost = net.get_role() == "host" and net.get_state() == "playing"
	if isHost and not hosting then
		for _, player in ipairs(net.get_players()) do
			spawnFor(player.id)
		end
	elseif not isHost and hosting then
		despawnAll()
	end
	hosting = isHost
	if net.get_role() == "offline" then
		return
	end
	local me = net.get_local_player()
	for _, avatar in ipairs(scene.find_entities("NetAvatar")) do
		if net.get_owner(avatar) == me then
			local x, y, z = transform.get_position(hero)
			transform.set_position(avatar, x, y, z)
			ui.set_visible(avatar, false)
		else
			ui.set_visible(avatar, true)
		end
	end
end
