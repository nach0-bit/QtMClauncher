-- Plugin de ejemplo de QtMC Launcher. Documentación: docs/PLUGINS.md
local total = 0

qtmc.log("Cargado (API " .. qtmc.api .. ")")

qtmc.on("before_play", function(e)
  qtmc.log("Vas a jugar " .. e.version .. " con " .. e.loader)
end)

qtmc.on("game_exit", function(e)
  total = total + e.seconds
  qtmc.log("Jugaste " .. e.seconds .. " s. En esta sesión del launcher: " .. total .. " s")
end)

qtmc.on("crash", function(e)
  qtmc.ui.message("Minecraft cerró con error (código " .. e.code .. "). Mirá la pestaña Registro.")
end)

qtmc.ui.button("Ver perfil", function()
  local p = qtmc.profile()
  qtmc.ui.message(p.profile .. ": " .. p.version .. " (" .. p.loader .. ")")
end)
