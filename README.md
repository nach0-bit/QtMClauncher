# QtMC Launcher

Launcher nativo para Minecraft Java escrito desde cero en **C++17 y Qt6**, diseñado para ofrecer el máximo rendimiento, bajo consumo de memoria y compatibilidad total en equipos de bajos recursos en Linux (probado en hardware de 2 núcleos).

## Características principales

* **Ultra liviano y nativo:** Sin Electron ni procesos pesados en segundo plano (~90 MB de RAM en uso). Disponible como paquete portable precompilado o compilado localmente para tu procesador (`-O3 -march=native`).
* **Optimización automática para Linux:**
  * Activa `mesa_glthread=true` por defecto para descargar llamadas OpenGL a un hilo separado en drivers Mesa.
  * Parchea automáticamente la pila ejecutable (`PT_GNU_STACK`) de las librerías nativas de LWJGL 2 para que versiones clásicas (como Minecraft 1.0–1.12) funcionen sin errores en `glibc` modernos.
  * Soporte integrado para *wrappers* como `gamemoderun` y `mangohud`.
* **Perfiles y JVM a medida:** Presets de recolección de basura (incluyendo `SerialGC` para CPUs de bajos recursos), detección automática de Java e instalación de Eclipse Temurin si falta.
* **Gestión completa de mods, loaders y modpacks:**
  * Soporte para **Fabric**, **Quilt**, **Forge** (1.13+), **NeoForge** (1.20.2+) y **Jar mods** clásicos (`jarmods/`).
  * Buscador e instalador directo de mods, shaders y resource packs desde **Modrinth** (con resolución automática de dependencias y pack de rendimiento en un clic).
  * Importación y exportación de modpacks `.mrpack`.
* **Servidor local integrado:** Descarga el `server.jar` oficial de Mojang, gestiona la aceptación del EULA, configura whitelist offline automática según la versión y ofrece consola interactiva desde el propio launcher.
* **Extras integrados:** Gestor de skins offline (`CustomSkinLoader`), copias de seguridad automáticas de mundos, visor de servidores con detección de modo online/offline, subida limpia de logs a `mclo.gs` y diagnóstico automático de crashes.

---

## Instalación rápida (un solo comando)

Abre una terminal y ejecuta el comando del canal que prefieras. El instalador te preguntará si querés descargar el **binario precompilado** (tarda segundos y trae Qt6 incluido) o **compilarlo en tu PC** (`-O3 -march=native`):

```bash
curl -fsSL https://raw.githubusercontent.com/nach0-bit/QtMClauncher/refs/heads/stable/Install.sh | bash
```

### Canales y métodos de instalación (4 opciones)

El proyecto funciona bajo un modelo **rolling release por commit** dividido en dos ramas:

| Canal | Rama | Descripción |
|-------|------|-------------|
| **stable** | `stable` | Versión probada y recomendada para uso diario. |
| **nightly** | `nightly` | Últimos cambios y funciones nuevas en prueba. |

Si querés evitar la pregunta interactiva o automatizar la instalación, podés elegir directamente cualquiera de las 4 combinaciones:

* **Stable — Binario precompilado (recomendado, rápido):**
  ```bash
  curl -fsSL https://raw.githubusercontent.com/nach0-bit/QtMClauncher/refs/heads/stable/Install.sh | bash -s -- --branch stable --binary
  ```
* **Stable — Compilar en tu PC (optimizado para tu CPU):**
  ```bash
  curl -fsSL https://raw.githubusercontent.com/nach0-bit/QtMClauncher/refs/heads/stable/Install.sh | bash -s -- --branch stable --build
  ```
* **Nightly — Binario precompilado (probar novedades al instante):**
  ```bash
  curl -fsSL https://raw.githubusercontent.com/nach0-bit/QtMClauncher/refs/heads/nightly/Install.sh | bash -s -- --branch nightly --binary
  ```
* **Nightly — Compilar en tu PC:**
  ```bash
  curl -fsSL https://raw.githubusercontent.com/nach0-bit/QtMClauncher/refs/heads/nightly/Install.sh | bash -s -- --branch nightly --build
  ```

*(Compatible con `Fedora`, `Arch Linux`, `Debian/Ubuntu` y `openSUSE`.)*

### Actualizar o desinstalar

* **Desde el launcher:** en la pestaña *Apariencia > Actualizaciones del launcher* elegís el canal (`Stable` o `Nightly`). Al abrirlo avisa si hay un commit nuevo en tu canal, y el botón *Actualizar ahora* abre una terminal y reinstala manteniendo el mismo método que elegiste al instalar (binario o compilado).
* **A mano:** volvé a ejecutar el comando de instalación que prefieras.
* **Compilación manual:** si compilás vos mismo sin `Install.sh`, el launcher no tiene información de commit y no avisa de actualizaciones.
* **Para desinstalar** (conservando tus mundos, instancias y perfiles en `~/.local/share/qtmclauncher`):

```bash
curl -fsSL https://raw.githubusercontent.com/nach0-bit/QtMClauncher/refs/heads/stable/Install.sh | bash -s -- --remove
```

---

## Compilación manual

Si prefieres clonar y compilar el código por tu cuenta:

```bash
git clone https://github.com/nach0-bit/QtMClauncher
cd QtMClauncher
cmake -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS="-O3 -march=native"
cmake --build build -j"\$(nproc)"
./build/qtmclauncher
```

Para compilar en equipos con poca RAM usando un solo hilo (sin LTO), podés ejecutar directamente `./build.sh`.

### Dependencias requeridas

* Compilador C++17 (`g++` o `clang++`) y `CMake` (≥ 3.16)
* `Qt6` (`Widgets` y `Network`)
* `unzip`, `tar` y librerías base de X11/OpenAL (`libXxf86vm`, `libXrandr`, `libXcursor`, `libXi`, `openal-soft`)

---

## Licencia

Distribuido bajo la licencia **GPLv3**. Consulta el archivo `LICENSE` para más información.
