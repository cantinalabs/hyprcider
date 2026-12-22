-- hyprland.lua features beyond Hyprland's example: submaps, plain Lua functions as
-- binds, start hooks, hl.load, require, reload from a bind.
hl.load("extra_part.lua")
local helpers = require("extra_helpers")

hl.config({ general = { gaps_in = { 3, 6, 3, 6 }, col = { inactive_border = 0xff595959 } } })

hl.on("hyprland.start", function()
    hl.exec_cmd("waybar")         -- skipped on macOS
    hl.exec_cmd("kitty --single")  -- runs
end)

hl.bind("SUPER + ALT + R", hl.dsp.submap("resize"))
hl.define_submap("resize", function()
    hl.bind("right", hl.dsp.window.resize({ x = 10, y = 0, relative = true }), { repeating = true })
    hl.bind("escape", hl.dsp.submap("reset"))
end)

counter = 0
hl.bind("SUPER + F12", function() counter = counter + 1; hl.dispatch(hl.dsp.focus({ workspace = 4 })) end)
hl.bind("SUPER + F11", hl.dsp.reload_config())
hl.bind("SUPER + G", hl.dsp.group.toggle())
hl.notification.create({ text = "hi", duration = 1000 })
hl.gesture({ fingers = 3, direction = "horizontal", action = "workspace" }) -- nothing to do on a Mac: loads
hl.bind("SUPER + H", function() helpers.mark() end)

if tostring(hl.version()):find("hyprmac") then
    hl.config({ hyprmac = { super_key = "option" } })
end
