-- Scene script of the example game: calls the host function its executable registers, then quits.

function on_create()
    local greeting = game.greet{name = "Owl"}
    print(greeting.text)
    scene.quit()
end
