# QtMC Launcher

Launcher nativo para Minecraft escrito en **C++ y Qt6**, diseñado desde cero para ofrecer el máximo rendimiento, bajo consumo de memoria y compatibilidad total en equipos de bajos recursos en Linux.

## Características principales

* **Ultra liviano y nativo:** Sin Electron ni procesos pesados en segundo plano. Se compila directamente para tu procesador (`-O3 -march=native`).
* **Optimización automática para Linux:**
  * Activa `mesa_glthread=true` por defecto para descargar llamadas OpenGL a un hilo separado en drivers Mesa.
  * Parchea automáticamente la pila ejecutable (`PT_GNU_STACK`) de las librerías nativas de LWJGL 2 para que versiones clásicas (como Minecraft 1.0–1.12) funcionen sin errores en `glibc` modernos.
  * Soporte integrado para *wrappers* como `gamemoderun` y `mangohud`.
* **Perfiles y JVM a medida:** Presets de recolección de basura (incluyendo `SerialGC` para CPUs de bajos recursos), detección automática de Java e instalación de Eclipse Temurin si falta.
* **Gestión completa de mods y modpacks:**
  * Buscador e instalador directo de mods, shaders y resource packs desde **Modrinth** (con resolución de dependencias).
  * Soporte para **Fabric**, **Quilt** y **Jar mods** clásicos (`jarmods/`).
  * Importación y exportación de modpacks `.mrpack`.
* **Extras integrados:** Gestor de skins offline (`CustomSkinLoader`), copias de seguridad automáticas de mundos, visor de servidores con detección de modo online/offline y diagnóstico automático de crashes.

---

## Instalación rápida (un solo comando)

Abre una terminal y ejecuta el siguiente comando. El instalador detectará tu distribución (`Fedora`, `Arch`, `Debian/Ubuntu` o `openSUSE`), instalará las dependencias necesarias, compilará el launcher optimizado para tu CPU y creará el acceso directo en el menú de aplicaciones:

```bash
curl -fsSL https://raw.githubusercontent.com/nach0-bit/QtMClauncher/refs/heads/stable/Install.sh | bash
```

### Canales: stable y nightly

El proyecto tiene dos ramas, y cada una es un canal de actualización:

| Canal | Rama | Para qué |
|-------|------|----------|
| **stable** | `stable` | Versión probada. Es la que instala el comando de arriba. |
| **nightly** | `nightly` | Cambios nuevos antes de que se prueben a fondo. Puede fallar. |

Para instalar nightly:

```bash
curl -fsSL https://raw.githubusercontent.com/nach0-bit/QtMClauncher/refs/heads/nightly/Install.sh | bash -s -- --branch nightly
```

### Actualizar o desinstalar

* **Desde el launcher:** en la pestaña *Apariencia > Actualizaciones del launcher* elegís el canal (Stable o Nightly). Al abrirlo avisa si hay una versión nueva en tu canal, y el botón *Actualizar ahora* abre una terminal y corre el instalador.
* **A mano:** volvé a ejecutar el comando de instalación del canal que quieras.
* **Compilación manual:** si compilás vos mismo sin `Install.sh`, el launcher no sabe de qué commit salió y no avisa de actualizaciones.
* **Para desinstalar** (conservando tus mundos y perfiles en `~/.local/share/qtmclauncher`):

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
cmake --build build -j"$(nproc)"
./build/qtmclauncher
```

### Dependencias requeridas

* Compilador C++17 (`g++` o `clang++`) y `CMake`
* `Qt6` (`Widgets` y `Network`)
* `unzip` y librerías base de X11/OpenAL (`libXxf86vm`, `libXrandr`, `libXcursor`, `libXi`, `openal-soft`)

---

## Licencia

Distribuido bajo la licencia **GPLv3**. Consulta el archivo `LICENSE` para más información.
