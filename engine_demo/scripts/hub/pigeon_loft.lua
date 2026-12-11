-- The pigeon loft of the hub: E opens a network session; as soon as a second player has joined, every machine plays the
-- hub as one match and each player sees the others walk (`net_avatars.lua`); then each E makes the pigeon flap its wings
-- on every machine and the pigeon above the loft is replicated from the host. With the loopback `address`, the first
-- runner of a machine hosts and a second one joins it; with the address of another machine, the loft joins its host.
properties = {
	{ name = "port", type = "int", default = 47770 },
	{ name = "address", type = "string", default = "127.0.0.1" },
	{ name = "match_scene", type = "string", default = "scenes/world_map.owl" },
}

local loftPort = 47770
local loftAddress = "127.0.0.1"
local matchScene = "scenes/world_map.owl"
local flaps = 0
-- Client: whether the host answered; a session lost before is a join that failed.
local joined = false

local function isOnline()
	return net.get_role() ~= "offline"
end

-- Shows a message of the loft and keeps its key in the game state, where a scenario reads it.
local function say(key, ...)
	gamestate.set("loft_message", key)
	ui.show_subtitle(string.format(tr(key), ...), 5)
end

local function isLoopback(where)
	return where == "127.0.0.1" or where == "localhost" or where == "::1"
end

-- Opens the session: "host", "client", or nil when neither starts. On this machine the first runner hosts; another
-- machine's address is joined, never hosted.
local function openSession()
	if isLoopback(loftAddress) and net.host(loftPort) then
		return "host"
	end
	if net.join(loftAddress, loftPort) then
		return "client"
	end
	return nil
end

local function showSession()
	gamestate.set("net_online", isOnline() and 1 or 0)
	gamestate.set("net_players", isOnline() and math.max(#net.get_players(), 1) or 1)
end

function on_create()
	loftPort = port
	loftAddress = address
	matchScene = match_scene
	joined = net.get_role() == "client"
	gamestate.set("pigeon_flaps", 0)
	gamestate.set("loft_message", "")
	net.set_player_name(tr("loft.player"))
	showSession()
end

function on_loft_interact()
	if isOnline() then
		net.rpc_all(entity_id, "flap", net.get_local_player())
		return
	end
	local role = openSession()
	if role == "host" then
		net.set_ready(true)
		say("loft.hosting", net.get_port())
	elseif role == "client" then
		joined = false
		say("loft.joining", loftAddress)
	else
		say("loft.offline")
		net.rpc_all(entity_id, "flap", net.get_local_player())
	end
	showSession()
end

net.remote("flap")
function flap(player)
	flaps = flaps + 1
	gamestate.set("pigeon_flaps", flaps)
	local stats = net.get_stats()
	say("loft.flap", player, stats.players, stats.ping)
end

function on_lobby_changed()
	showSession()
	if net.get_state() ~= "lobby" then
		return
	end
	if not net.is_server() then
		if not joined then
			joined = true
			say("loft.reached", loftAddress)
		end
		net.set_ready(true)
	elseif #net.get_players() >= 2 and net.is_everyone_ready() then
		net.start_match(matchScene)
	end
end

function on_match_start()
	showSession()
	say("loft.match", #net.get_players())
end

function on_player_join(player)
	say("loft.joined", player)
end

function on_player_leave(player)
	say("loft.left", player)
end

function on_disconnected(reason)
	gamestate.set("net_online", 0)
	gamestate.set("net_players", 1)
	if net.is_server() or joined then
		say("loft.disconnected", reason)
	else
		say("loft.unreachable", loftAddress, loftPort, reason)
	end
	joined = false
end
