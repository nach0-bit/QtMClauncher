# Plugins de QtMC Launcher (API 1)

Un plugin es una carpeta con dos archivos dentro de `plugins/`, en la carpeta de datos del launcher
(botón **Abrir carpeta** de la pestaña *Plugins*; en Linux, `~/.local/share/qtmclauncher/plugins/`).

```
plugins/
└─ mi-plugin/          ← el nombre de la carpeta es el id (letras, números, . _ -)
   ├─ plugin.json
   └─ main.lua
```

`plugin.json`:

```json
{ "name": "Mi plugin", "version": "1.0", "author": "vos", "description": "Qué hace, en una línea." }
```

`main.lua` se ejecuta al activar el plugin (y al abrir el launcher, si quedó activado). Lo normal es que ahí registre
eventos y botones. Hay un ejemplo completo en [`examples/plugins/ejemplo`](../examples/plugins/ejemplo), que también se
puede crear desde la pestaña con **Crear ejemplo**.

## API

| Función | Qué hace |
|---|---|
| `qtmc.api` | Versión de la API (ahora `1`) |
| `qtmc.log(...)` o `print(...)` | Escribe en la pestaña *Registro*, con el nombre del plugin |
| `qtmc.on(evento, función)` | Llama a la función cuando pasa el evento |
| `qtmc.profile()` | Tabla con el perfil elegido: `profile`, `version`, `loader`, `user` |
| `qtmc.ui.button(texto, función)` | Agrega un botón en la tarjeta del plugin (hasta 8) |
| `qtmc.ui.message(texto)` | Muestra un mensaje (se abre cuando tu función termina; máximo 3 pendientes) |

## Eventos

Cada función recibe una tabla. Todas traen `profile`, `version`, `loader` y `user`.

| Evento | Cuándo | Campos extra |
|---|---|---|
| `before_play` | Al tocar **Jugar**, antes de preparar el juego | — |
| `game_exit` | Cuando Minecraft se cierra | `seconds`: cuánto duró |
| `crash` | Cuando Minecraft cierra con error (no al tocar *Detener*) | `code`: código de salida |

Un plugin no puede cancelar ni cambiar el lanzamiento en esta versión.

```lua
qtmc.on("game_exit", function(e)
  qtmc.log("Jugaste " .. e.seconds .. " segundos a " .. e.version)
end)
```

## Qué puede y qué no puede hacer

- Disponible: la base de Lua 5.4 y las librerías `string`, `table`, `math`, `utf8` y `coroutine`.
- **No** hay acceso a archivos, procesos, red ni módulos: no existen `io`, `os`, `require`, `load`, `dofile` ni `debug`.
- Solo código de texto (no bytecode). `setmetatable` no acepta `__gc`.
- Límites: **32 MB** de memoria por plugin y **2 segundos** por llamada. Si un plugin los supera, se detiene.
- Las variables viven mientras el launcher está abierto: todavía no hay forma de guardar datos.
- Todo corre en el hilo de la interfaz: hacé funciones cortas.

**Seguridad:** el aislamiento es básico y no está auditado. Por ejemplo, un patrón de texto muy rebuscado
(`string.find` con muchos `.*`) puede colgar el launcher, porque esa parte no se puede interrumpir. Activá solo plugins
de gente en la que confíes.

## Para compartir un plugin

Comprimí la carpeta en un `.zip`. Quien lo reciba la extrae dentro de `plugins/`, toca **Recargar** y la activa.
