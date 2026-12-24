# QtMC Launcher — Documentación del código

Guía para entender cómo está hecho el launcher y por dónde meter mano. Describe el código tal como está en la rama
`nightly`; si algo no coincide con lo que ves, el código manda (y conviene corregir este documento).

> **Estado de las pruebas.** No hay tests automáticos en el repo. Lo que se probó a mano en Linux (Arch): perfiles,
> Fabric, Forge 1.20.1, NeoForge, gestor de mods, servidor local, subida de logs y el aviso de actualizaciones.
> **Windows nunca se probó.** Más detalles en [Limitaciones](#18-limitaciones-conocidas-y-pendientes).

## Índice

1. [Qué es y cómo se organiza](#1-qué-es-y-cómo-se-organiza)
2. [Mapa del código](#2-mapa-del-código)
3. [Compilar y ejecutar](#3-compilar-y-ejecutar)
4. [Arranque del programa](#4-arranque-del-programa)
5. [Hilos y convenciones](#5-hilos-y-convenciones)
6. [Datos: perfiles, ajustes y carpetas](#6-datos-perfiles-ajustes-y-carpetas)
7. [Qué pasa al tocar «Jugar»](#7-qué-pasa-al-tocar-jugar)
8. [Versiones, loaders y mezcla de JSON](#8-versiones-loaders-y-mezcla-de-json)
9. [Forge y NeoForge](#9-forge-y-neoforge)
10. [Java](#10-java)
11. [Descargas y verificación](#11-descargas-y-verificación)
12. [Mods, Modrinth y modpacks](#12-mods-modrinth-y-modpacks)
13. [Servidores](#13-servidores)
14. [Actualizador del launcher](#14-actualizador-del-launcher)
15. [Registro, diagnóstico y reportes](#15-registro-diagnóstico-y-reportes)
16. [Interfaz y tema](#16-interfaz-y-tema)
17. [Cómo agregar cosas (recetas)](#17-cómo-agregar-cosas-recetas)
18. [Limitaciones conocidas y pendientes](#18-limitaciones-conocidas-y-pendientes)
19. [Glosario](#19-glosario)

---

## 1. Qué es y cómo se organiza

Launcher de Minecraft Java escrito en **C++17 con Qt 6** (`Widgets` y `Network`). Funciona **sin cuenta premium**
(usuario offline) y está pensado para Linux; el código tiene ramas para Windows pero no se probó.

La idea general, en tres capas:

```
   ui/            Ventanas y diálogos (Qt Widgets). No hace trabajo pesado.
     │  señales / hilos
   core/          Worker: arma y lanza Minecraft. Http: red. ForgeLoader: elección de versiones de Forge.
     │
   utils/ mods/ models/   Piezas sueltas: archivos, Java, JSON de versiones, Modrinth, perfiles.
```

Las ramas de GitHub son los **canales de actualización**: `stable` (probada) y `nightly` (pruebas).
Ver [sección 14](#14-actualizador-del-launcher).

## 2. Mapa del código

Líneas aproximadas entre paréntesis.

```
CMakeLists.txt          Build (Qt6, LTO, PGO opcional, QTMC_COMMIT / QTMC_CHANNEL)
Install.sh              Instalador de un comando: binario precompilado o compilar (--binary/--build, --branch, --remove)
packaging/
└─ bundle-linux.sh      Arma el paquete portable de Linux (binario + Qt + plugins) para publicarlo como binario precompilado
install-local.sh        Instala el binario ya compilado + entrada de menú
build.sh                Compilación liviana (1 hilo, -O1) y ejecución
qtmclauncher.rc         Ícono para Windows
src/
├─ main.cpp             (27)   Arranque: tema, Worker, Store, ventana
├─ core/
│  ├─ Worker.h/.cpp     (975)  El corazón: descarga, arma el comando y lanza el juego; import/export .mrpack
│  ├─ Http.h/.cpp       (74)   Red bloqueante: get/post/getToFile + fetchTask (descarga verificada)
│  ├─ ForgeLoader.h/.cpp(105)  Elegir/entender versiones de Forge y NeoForge (funciones puras)
│  └─ ZipWriter.h/.cpp  (86)   Escritor de .zip propio (para exportar .mrpack)
├─ models/
│  ├─ Profile.h         (67)   struct Profile + struct Store (lista de perfiles)
│  ├─ Store.cpp         (55)   Guardar/cargar profiles.json, nombres únicos
│  └─ Loader.h          (41)   enum LoaderKind y helpers (nombres de Modrinth por loader)
├─ mods/
│  ├─ ModManager.h/.cpp (137)  Revisar, activar/desactivar y actualizar mods
│  └─ Modrinth.h/.cpp   (63)   Instalador con dependencias + pack de rendimiento
├─ ui/
│  ├─ MainWindow.h/.cpp (1146) Ventana principal, pestañas y botón Jugar
│  ├─ Dialogs.h/.cpp    (1067) Diálogos: Modrinth, skins, shaders, modpacks, mundos, servidores, gestor de mods
│  ├─ ServerDialog.h/.cpp (473) Servidor local de Minecraft
│  ├─ LogView.h/.cpp    (92)   Visor de registro con filtros de nivel
│  └─ Theme.h/.cpp      (113)  Tema claro/oscuro, color de acento, QSS externo
└─ utils/
   ├─ FileManager.h/.cpp(225)  SHA1 con caché, zip, copiar, backups, opciones de PC modesta
   ├─ JavaFinder.h/.cpp (71)   Detectar Java instalado y bajar Temurin
   ├─ JsonParser.h/.cpp (66)   Reglas de SO y mezcla de JSON de versiones
   ├─ Updater.h/.cpp    (87)   Aviso de versión nueva del launcher
   ├─ BugReport.h/.cpp  (78)   Reporte para issues y limpieza de datos personales
   └─ Notifier.h/.cpp   (17)   Notificaciones del sistema
```

## 3. Compilar y ejecutar

**Requisitos:** compilador C++17, CMake ≥ 3.16, Qt 6 (`Widgets`, `Network`; se compiló con 6.4), y en ejecución `unzip`
(Linux) y `tar` (se usan para natives, Java, backups y leer instaladores). Para LWJGL 2 hacen falta las librerías X11/OpenAL del sistema.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
./build/qtmclauncher
```

Opciones de CMake:

| Opción | Para qué |
|---|---|
| `QTMC_LTO` (ON) | Optimización en tiempo de enlace en Release |
| `QTMC_PGO` (`OFF`/`GENERATE`/`USE`) | Optimización guiada por perfil (GCC/Clang); datos en `QTMC_PGO_DIR` |
| `QTMC_COMMIT` | Hash del commit del que sale el binario. Lo pasa `Install.sh`; vacío en compilaciones manuales |
| `QTMC_CHANNEL` | `stable` o `nightly`. Igual que arriba |

Scripts:

- **`Install.sh`**: el comando de instalación del README. Dos métodos (`--binary`, `--build`; sin flag pregunta, y sin
  terminal usa el binario). Ver [«Binario precompilado»](#binario-precompilado) más abajo.
  - *Compilar:* clona la rama, instala dependencias (dnf/apt/pacman/zypper), compila con `-O3 -march=native` pasando
    `QTMC_COMMIT`/`QTMC_CHANNEL` e instala.
  - *Binario:* descarga y verifica el paquete portable, lo prueba (`--version`) y lo instala. Si falla y el método no fue
    forzado con `--binary`, compila en su lugar.
  - Opciones útiles: `--no-deps` (no instala paquetes), `QTMC_BIN_BASE=<url>` (descargar de otro lugar; sirve para probar).
  - En los dos casos escribe `install-method` junto al ejecutable y crea el enlace y el acceso directo.
- **`build.sh`**: para PCs modestas; compila con un hilo, sin LTO, y ejecuta.
- **`install-local.sh`**: copia un binario ya compilado a `~/.local/opt/qtmclauncher` y crea la entrada de menú.

### Binario precompilado

Un flujo de GitHub Actions compila en cada `push` a `stable` o `nightly` y publica el resultado en una *release* rodante
con el tag `bin-<rama>` (`bin-stable`, `bin-nightly`). Lo que `Install.sh` espera encontrar:

| Archivo | Contenido |
|---|---|
| `qtmclauncher-linux-x86_64.tar.gz` | Una carpeta `qtmclauncher/` con el binario, `lib/` (Qt y dependencias), `plugins/`, `qt.conf`, el ícono y `LEEME.txt` |
| `qtmclauncher-linux-x86_64.tar.gz.sha256` | Salida de `sha256sum` del archivo anterior |

Requisitos para que el paquete sirva:

- **Compilar pasando `-DQTMC_COMMIT=<sha> -DQTMC_CHANNEL=<rama>`**, para que el aviso de actualizaciones sepa qué commit es.
- Armarlo con `packaging/bundle-linux.sh <binario> <salida> [plugins-de-Qt]`: copia el binario, los plugins de Qt que
  usa el launcher y las librerías de las que dependen (vía `ldd`), les pone `RUNPATH` relativo con `patchelf` y escribe
  `qt.conf` para que Qt encuentre sus plugins junto al ejecutable. **No** incluye glibc, libstdc++ ni OpenGL/EGL/DRM
  (son del sistema y del driver de video; mezclarlas rompe el arranque), ni las librerías base de X11, fuentes, glib y dbus.
- Compilar en una distribución **vieja** (hoy Ubuntu 22.04, glibc 2.35): el binario corre en cualquiera con una glibc igual
  o más nueva, no al revés.
- El binario debe responder a `--version` (lo usa el instalador como prueba de humo: comprueba que arranca y que Qt
  encuentra OpenSSL).

## 4. Arranque del programa

`src/main.cpp` hace, en orden:

1. Crea `QApplication` y abre los ajustes (`QSettings("qtmclauncher", "qtmclauncher")`).
2. `applyTheme(cfg)` aplica el tema.
3. Crea el `Worker` y fija `worker.root` = `~/.local/share/qtmclauncher` (en Linux). Esa carpeta es **la raíz de todos los datos**.
4. Carga la caché de hashes (`hash-cache.json`) y el `Store` de perfiles.
5. Crea `MainWindow(cfg, worker, store)`.
6. Lanza en un hilo `worker.fetchManifest()`, que baja la lista de versiones de Mojang y emite `manifestReady`.

## 5. Hilos y convenciones

### Modelo de hilos

- **Todo lo visual vive en el hilo de la interfaz.** Nada de red ni de disco pesado ahí.
- Las tareas largas se ejecutan en `QThread::create(...)`. El patrón que se repite en todo el código:

  ```cpp
  auto res = std::make_shared<Resultado>();                 // donde el hilo deja su resultado
  QThread *t = QThread::create([res, /*copias*/] { /* trabajo bloqueante */ });
  QObject::connect(t, &QThread::finished, this, [this, res] { /* volver a la interfaz */ });
  QObject::connect(t, &QThread::finished, t, &QObject::deleteLater);
  t->start();
  ```

- `Worker` **no** se mueve a otro hilo: sus métodos (`run`, `importPack`, `fetchManifest`) se llaman *desde* un hilo
  creado con `QThread::create`. Cuando emite una señal (`log`, `progress`, `done`…), Qt la entrega a la interfaz en
  modo *queued* porque el emisor y el receptor viven en hilos distintos.
- **`Http` no se comparte entre hilos**: cada hilo crea el suyo (contiene un `QNetworkAccessManager`). `Http::get`
  bloquea con un `QEventLoop` local.
- Para cancelar, `Worker::requestStop()` activa `stopFlag` (un `std::atomic<bool>`) y los bucles largos lo revisan.

### Convenciones

- Comentarios, mensajes y nombres de la interfaz **en español**; los identificadores en inglés/español mezclado.
- Las clases de interfaz **no usan `Q_OBJECT`**: las conexiones son lambdas con un objeto de contexto (`this`).
  Solo `Worker` tiene `Q_OBJECT` (necesita señales); `CMAKE_AUTOMOC` se ocupa.
- `MainWindow` agrupa los controles que se bloquean mientras corre el juego en `formBox` (`WidgetGroup`).
- Los datos de perfil viajan como `struct` (`Profile`, `Params`), no como clases.

## 6. Datos: perfiles, ajustes y carpetas

### `Profile` (`models/Profile.h`)

Se guarda en `profiles.json` (junto con `current`, el índice del perfil elegido). Los campos nuevos se agregan **al final**
y con valor por defecto en `fromJson`, así los archivos viejos siguen cargando.

| Campo | Qué es |
|---|---|
| `name`, `dir` | Nombre visible y carpeta de la instancia (`instances/<slug>`) |
| `user` | Usuario offline (3–16 caracteres: letras, números o `_`) |
| `version` | Id de la versión de Minecraft («1.20.1», «24w14a»…) |
| `loader` | `LoaderKind`: 0 Vanilla, 1 Fabric, 2 Quilt, 3 Forge, 4 NeoForge. **No reordenar**: se guarda el número |
| `loaderVersion` | Forge/NeoForge: versión elegida («47.4.32»). Vacía = automática; se fija sola la primera vez |
| `java`, `autoJava` | Ruta de Java y si se elige solo |
| `ramMb`, `preset`, `extra` | Memoria, preset de JVM (0 ninguno, 1 equilibrado, 2 Aikar, 3 SerialGC) y argumentos extra |
| `width`, `height`, `fullscreen` | Resolución de la ventana |
| `server` | Servidor al que entrar directo («host:puerto») |
| `wrapper`, `envVars` | Comando previo (`gamemoderun mangohud`) y variables de entorno |
| `customJar` | `client.jar` propio en vez del oficial |
| `playSeconds`, `lastPlayed` | Tiempo total jugado y fin de la última partida |

`Store` guarda/carga la lista, calcula carpetas únicas (`uniqueDir`) y valida nombres repetidos (`nameTaken`). Si no hay
`profiles.json`, migra los ajustes viejos de `QSettings` a un perfil «Default».

### Ajustes globales (`QSettings`)

Claves actuales: `dark`, `accent`, `qss` (tema), `checkmods`, `autobackup` (casillas de Jugar), `notifyupdates`
(avisar de mods), `notifylauncher` y `channel` (actualizaciones del launcher). Otras (`user`, `version`, `ram`…) existen
solo para migrar instalaciones antiguas.

### Carpetas bajo `~/.local/share/qtmclauncher/`

```
profiles.json        Perfiles
hash-cache.json      Caché de SHA1 (ver sección 11)
servers.json         Lista de servidores del diálogo «Servidores»
versions/<id>/       JSON y jar de cada versión (incluye las de Forge/NeoForge que deja el instalador)
libraries/           Librerías compartidas por todas las versiones
assets/              Assets compartidos
runtimes/            Java descargados (Temurin)
instances/<slug>/    Una carpeta de juego por perfil: mods/, config/, saves/, resourcepacks/, shaderpacks/,
                     backups/ (copias de mundos), mods_old/ (mods reemplazados), jarmods/, options.txt…
game/                Instancia del perfil «Default» heredado (instalaciones antiguas)
logs/                Un .log por partida (se conservan los últimos 20)
loaders/             Instaladores de Forge/NeoForge descargados y archivos «.id» (ver sección 9)
servers/<versión>/   Un servidor local por versión (server.jar, mundo, qtmc-server.json…)
tmp/                 Temporales (modpacks, jarmods); se borran al terminar cada operación
launcher_profiles.json   Archivo vacío que exige el instalador de Forge
```

## 7. Qué pasa al tocar «Jugar»

### En la interfaz (`MainWindow::connectPlay`)

1. Si ya está corriendo, el botón es «Detener» → `worker.requestStop()`.
2. `storeCurrent()` vuelca los controles al `Profile`; se arma `Params` (**inicialización posicional**, ver
   [recetas](#17-cómo-agregar-cosas-recetas)).
3. Validaciones: versión elegida y nombre de usuario.
4. Si «Revisar mods» está activa y hay loader: `checkMods()` y, si encuentra problemas, pregunta si seguir.
5. Abre el archivo de log (`logs/<fecha>_<perfil>.log`) y poda los viejos.
6. Si «Backup automático» está activa: `autoBackupWorlds()`.
7. Bloquea el formulario y lanza `worker.run(p)` en un hilo.

### En el `Worker` (`Worker::launch`)

1. **Forge/NeoForge:** `prepareForgeLike()` instala/ubica la versión y, desde acá, el perfil se trata como vanilla con
   `p.version = <id de Forge>` ([sección 9](#9-forge-y-neoforge)).
2. **Datos de la versión:** `loadVersionJson()` baja/lee el JSON, resuelve `inheritsFrom` y mezcla con
   `mergeVersionJson()`. Devuelve también `jarVerId`: de qué versión sale el `client.jar`.
3. **Fabric/Quilt:** `loadLoader()` baja el perfil del loader y lo mezcla (exige Minecraft ≥ 1.14).
4. **Java:** se calcula el mínimo que pide la versión ([sección 10](#10-java)); se elige o se descarga.
5. **`client.jar`:** el propio del perfil (`customJar`), o el oficial, o el resultado de aplicar `jarmods/`
   (`buildJarmodClient`: mezcla el cliente con los `.zip`/`.jar` de esa carpeta en un jar nuevo).
6. **Librerías:** se filtran con `rulesAllow()` (reglas de SO), se agregan los *natives* y el índice de assets.
7. **Descarga:** `downloadAll()` baja y verifica todo en paralelo (hasta 8 hilos).
8. **Natives:** se extraen con `unzip` y se les quita el flag de pila ejecutable (`clearExecStack`, equivale a
   `execstack -c`) para que carguen con glibc nuevo.
9. **Argumentos:** se sustituyen las variables `${...}` (usuario, directorios, classpath, `version_name`,
   `library_directory`, `classpath_separator`…). Se arma: `-Xms/-Xmx`, preset, argumentos extra, JVM de la versión,
   clase principal y argumentos del juego (resolución, pantalla completa, servidor).
   Para entrar a un servidor usa `--quickPlayMultiplayer` si la versión lo soporta (1.20+) y `--server/--port` si no.
10. **Entorno (Linux):** variables del perfil; `LD_LIBRARY_PATH` con las carpetas `lib` del Java elegido y la de natives;
    `GLIBC_TUNABLES=glibc.rtld.execstack=2` y `mesa_glthread=true` (estas dos solo si el usuario no las definió).
    Si hay «comando previo» (`wrapper`), se antepone.
11. **LWJGL 2 (≤ 1.12):** antes de lanzar se revisan con `ldd` las librerías X11 que falten y se detecta
    `ELFCLASS32`.
12. **Ejecución:** `QProcess` con la salida unificada; cada trozo va a `log`. Al terminar emite `gameStopped`; si el
    código no es 0, corre `diagnose()` sobre toda la salida.

Señales de `Worker` que usa la ventana: `log`, `progress`, `done`, `notice` (avisos del sistema), `javaResolved`,
`loaderResolved` (para fijar la versión de Forge en el perfil), `gameStarted`/`gameStopped` (tiempo de juego),
`manifestReady`, `packDone`.

## 8. Versiones, loaders y mezcla de JSON

Una «versión» de Minecraft es un JSON (de Mojang o generado) con `libraries`, `arguments`, `mainClass`,
`downloads`, `assetIndex`, `javaVersion` y, si es un derivado, `inheritsFrom`.

- **`loadVersionJson`** carga un id; si tiene `inheritsFrom` carga primero el padre y mezcla. Primero busca el JSON en
  `versions/<id>/`, y si no está, lo baja de la URL del manifest.
- **`mergeVersionJson(base, child)`** (`utils/JsonParser.cpp`):
  - Las librerías del **hijo van primero** y **pisan** a las del padre con el mismo `grupo:artefacto[:clasificador]`
    (la versión no cuenta). Es lo que hace el launcher oficial; sin esto Forge deja dos versiones de la misma
    librería en el classpath y no arranca.
  - `mainClass` se reemplaza; los `arguments` (jvm/game) del hijo se **agregan** a los del padre.
- **`jarVerId`**: id de la versión de la que sale el `client.jar`. Para un perfil de Forge/Fabric es la de Minecraft
  (porque el JSON del loader no trae `downloads.client`).
- **`${version_name}` se llena con `jarVerId`**, no con el id del perfil. No es un capricho: Forge pasa
  `-DignoreList=…,${version_name}.jar` para que su cargador deje afuera al jar vanilla; si el nombre no coincide, el
  vanilla queda en el *module path* y Java falla con `ResolutionException … export package`.
- **Fabric/Quilt** (`loadLoader`): consulta `meta.fabricmc.net/v2/versions/loader/<mc>` (o `meta.quiltmc.org/v3/…`),
  elige una versión del loader, baja su `profile/json` y lo mezcla igual.
- **Versiones viejas** (`minecraftArguments` en vez de `arguments`): se parte el string por espacios y se sustituyen
  las mismas variables.

## 9. Forge y NeoForge

Soportados **solo con Minecraft 1.13 o superior** (NeoForge: desde la 1.20.2). Se usa el **instalador oficial**
en modo sin ventana; después se arranca la versión que deja instalada, como a cualquier otra.

`core/ForgeLoader.*` son funciones puras (no hacen red ni tocan la interfaz) y por eso se pueden probar con datos de
ejemplo:

| Función | Qué hace |
|---|---|
| `pickForgeVersion(json, mc)` | De `promotions_slim.json`: la versión *recomendada*, o la última |
| `pickNeoForgeVersion(xml, mc)` | De `maven-metadata.xml`: la última estable (si solo hay beta, la última beta) |
| `neoForgePrefix(mc)` | `1.21.1` → `21.1.`; `1.21` → `21.0.`; vacío antes de la 1.20.2 |
| `loaderInstallerUrl`, `expectedVersionId` | URL del instalador en el Maven oficial e id esperado (`1.20.1-forge-47.2.0`, `neoforge-21.1.77`) |
| `installedLoaderVersion(root, loader, mc)` | La versión más nueva que ya está en `versions/` |
| `readInstallerVersionId(jar)` | Lee `install_profile.json` del instalador (con `unzip -p`) para saber el id real |
| `compareDotted`, `parseMcVersion`, `modernForgeSupported` | Utilidades de versiones |

`Worker::prepareForgeLike` hace el trabajo, en este orden:

1. **Validaciones:** Minecraft ≥ 1.13; NeoForge ≥ 1.20.2; la versión del loader solo admite `[0-9A-Za-z._-]`.
2. **Si ya está instalada** (versión fijada en el perfil, o la más nueva instalada) → la usa **sin tocar la red**.
3. **Elige versión** consultando Forge (`files.minecraftforge.net`) o NeoForge (`maven.neoforged.net`), y emite
   `loaderResolved` para que el perfil la **fije**.
4. **Baja Minecraft** (JSON y jar): el instalador los necesita.
5. **Elige/baja Java** (el que pide esa versión de Minecraft).
6. **Baja el instalador** a `loaders/installers/` y lo verifica con el `.sha1` del mismo Maven.
7. **Crea** `launcher_profiles.json` y `launcher_profiles_microsoft_store.json` si faltan (el instalador los exige).
8. **Corre** `java -jar <instalador> --installClient <root>`; las líneas útiles van al log marcadas `[instalador]`.
9. **Comprueba** que exista `versions/<id>/<id>.json`, guarda el id real en `loaders/<loader>-<mc>-<versión>.id` y devuelve el id.

Lo que **no** hay todavía: Forge de la 1.12.2 y anteriores (su instalador no tiene modo sin ventana) — ver pendientes.

## 10. Java

`utils/JavaFinder.cpp`:

- **`findJavas(extraRoot)`**: busca en `/usr/lib/jvm` (Linux) o en `Program Files` (Windows) y en `runtimes/`; para cada
  uno lee el archivo `release` y saca la versión mayor.
- **`pickJava(required, …)`**: el Java **más chico** que cumpla el mínimo.
- **`downloadJava`**: baja **Eclipse Temurin** de `api.adoptium.net` (feature release 8, 11, 17, 21 o 25 según lo pedido)
  a `runtimes/` y lo extrae con `tar`.

El mínimo sale de `javaVersion.majorVersion` del JSON de la versión. **Las versiones que usan LWJGL 2 (≤ 1.12) exigen
Java 8 exacto.** Si «Java automático» no encuentra uno, el launcher lo descarga; si el usuario desactivó el modo
automático, usa la ruta del perfil (`java`).

## 11. Descargas y verificación

- **`Http`** (`core/Http.h`): `get` y `post` (JSON) bloqueantes, `getToFile` (a `.part` y renombra al terminar, con
  progreso). Siempre manda `User-Agent: qtmclauncher/1.0`, sigue redirecciones seguras y tiene timeout.
- **`fetchTask(http, Task{url, path, sha1})`**:
  - Si el archivo ya está y coincide con el SHA1 → no baja nada. Si **no hay SHA1** y el archivo existe, también se
    da por bueno.
  - Si no, baja (hasta 3 intentos), **verifica el SHA1 antes de escribir** y guarda de forma atómica (`QSaveFile`).
  - Con URL vacía y el archivo ausente devuelve `false`.
- **`Worker::downloadAll`**: elimina duplicados por ruta (los assets repiten objetos), reparte las tareas entre hasta 8
  hilos (cada uno con su `Http`), emite `progress` y avisa al terminar si bajó ≥ 50 MB.
- **Caché de hashes** (`FileManager`): `fileMatchesSha1` recuerda el resultado por *(ruta, tamaño, fecha de
  modificación)* en `hash-cache.json`, así no relee miles de archivos en cada arranque.

## 12. Mods, Modrinth y modpacks

### Loaders y Modrinth (`models/Loader.h`)

`modrinthLoaders(loader)` devuelve qué loaders pedirle a Modrinth: Fabric → `fabric`; Quilt → `quilt` y `fabric`; Forge →
`forge`; NeoForge → `neoforge`. Lo usan el buscador (facetas), el instalador y el buscador de actualizaciones.

### `mods/Modrinth.cpp`

- **`ModrinthInstaller`**: instala un proyecto eligiendo la versión que coincide con la de Minecraft y el loader, y
  resuelve **dependencias obligatorias** (respeta `version_id` exacto). Solo acepta archivos de
  `https://cdn.modrinth.com/`.
- **`installPerformancePack`**: Fabric API, Sodium, Lithium, FerriteCore, ModernFix, ImmediatelyFast, EntityCulling.
  **Solo Fabric.**

### `mods/ModManager.cpp`

- `checkMods(modsDir)`: lee `fabric.mod.json` de cada `.jar` y avisa de **duplicados** y **dependencias faltantes**.
  *No entiende `mods.toml` (Forge/NeoForge): esos mods simplemente se ignoran.*
- `setModEnabled`: activa/desactiva renombrando `.jar` ↔ `.jar.disabled`.
- `findModUpdates` / `applyModUpdate`: calculan el SHA1 de cada mod, se lo mandan a Modrinth
  (`version_files/update`) y, si hay versión nueva, la bajan y verifican, **mueven la vieja a `mods_old/`** y ponen la
  nueva. Si algo falla, el original queda donde estaba.
- `installLocalMods`: copia `.jar` sueltos (o los de una carpeta) sin pisar los existentes.

### Skins y shaders (`ui/Dialogs.cpp`)

- **Skins offline:** instala *CustomSkinLoader* y copia el PNG a `CustomSkinLoader/LocalSkin/`; muestra una vista previa
  y puede bajar la skin de un jugador premium por las APIs públicas de Mojang. **Solo Fabric/Quilt.**
- **Shaders:** instala Iris + Sodium y activa/desactiva el pack editando `config/iris.properties`. **Solo Fabric/Quilt.**

### Modpacks `.mrpack`

- **Importar** (`Worker::doImportPack`): lee `modrinth.index.json`, detecta el loader por las `dependencies`
  (`fabric-loader`, `quilt-loader`, `neoforge`, `forge`) y baja cada archivo verificando su SHA1. Por seguridad rechaza
  rutas absolutas o con `..`, y solo baja por HTTPS desde `cdn.modrinth.com`, `github.com`,
  `raw.githubusercontent.com` y `gitlab.com`. Después copia los `overrides` (y `client-overrides`). Crea un perfil nuevo.
- **Exportar** (`exportMrpack` + `ZipWriter`): genera el `.mrpack` enlazando por hash lo que está en Modrinth y
  embebiendo el resto según las opciones (`ExportOpts`: config, no-Modrinth, skins, `servers.dat`, mundos). Escribe la
  dependencia del loader, incluido Forge/NeoForge. `ZipWriter` es un zip propio sin Zip64 con CRC32 propio.

### Mundos y backups

`autoBackupWorlds(instDir, keep)` (al jugar, si la casilla está activa) hace un `<mundo>__auto-<fecha>.tar.gz` en
`backups/` por cada mundo, conserva los últimos 5 y se salta el mundo si su `level.dat` no cambió desde el último backup.
El diálogo de mundos permite **crear** un backup, **restaurar** (si el mundo ya existe, lo aparta como
`backups/<mundo>.antes-de-restaurar-<fecha>`), **eliminar** un backup y **abrir** la carpeta de backups.

## 13. Servidores

### Diálogo «Servidores» (`serversDialog`, `servers.json`)

Lista de servidores con **Server List Ping** (jugadores, versión, MOTD y ping; implementado a mano sobre
`QTcpSocket` con VarInts) y **«Probar acceso»**: intenta iniciar sesión sin completarla para distinguir
«solo premium» / «acepta no premium» / lista blanca / versión distinta.

### Servidor local (`ui/ServerDialog.*`, clase `LocalServerDialog`)

Un servidor oficial de Mojang corriendo en la PC del usuario, **sin premium** (`online-mode=false`) y con lista blanca.

- **Carpeta:** `servers/<versión>/` con `server.jar`, `eula.txt`, `server.properties`, la lista blanca, el mundo y
  `qtmc-server.json` (lo que elige el usuario: RAM, puerto, red local, nombres).
- **Iniciar:**
  1. Valida los nombres (`[A-Za-z0-9_]{3,16}`) y que la lista no esté vacía.
  2. **EULA:** si `eula.txt` no dice `eula=true`, muestra el enlace de Mojang y **pide aceptación**; nunca la acepta solo.
  3. En un hilo: lee el JSON de la versión (local o del manifest), toma `downloads.server`, **solo acepta hosts de
     Mojang** (`piston-data.mojang.com`, `launcher.mojang.com` por HTTPS y con SHA1), baja y verifica el `server.jar`,
     y elige/baja Java.
  4. `writeServerFiles`: escribe `server-port`, `online-mode=false`, `white-list=true`, `enforce-whitelist=true` y
     `server-ip` (`127.0.0.1` si «solo esta PC», vacío si se permite la red local), más la lista blanca.
  5. Lanza `java -Xms… -Xmx… -jar server.jar nogui` en esa carpeta; la consola va a un visor y hay una línea para
     escribir comandos (`stdin`).
- **Lista blanca según versión:** hasta la **1.7.5** es `white-list.txt` (un nombre por línea); desde la **1.7.6** es
  `whitelist.json` con UUID. En modo offline el UUID es el **offline** (`offlineUuid()` en `Worker.cpp`), el mismo que usa
  el cliente.
- **Seguridad:** por defecto escucha solo en `127.0.0.1`. Con la red local activada el modo no premium **no verifica la
  identidad**: cualquiera en la red puede usar el nombre de alguien de la lista. No exponer el puerto a internet.
- **Detener:** envía `stop`, espera y, si hace falta, `terminate` y luego `kill`. `shutdown()` se llama al cerrar el
  launcher (guarda el mundo antes).
- **Estado persistente:** cerrar la ventana solo la oculta; el servidor sigue. `MainWindow` conserva el diálogo y la
  tarjeta «Servidor local» muestra «En marcha».

## 14. Actualizador del launcher

No hay *releases*: cada rama es un canal y se compara **commit contra commit**.

- **Qué sabe el binario de sí mismo:** `QTMC_COMMIT` y `QTMC_CHANNEL` (los fija `Install.sh` al compilar). En una
  compilación manual quedan vacíos y el aviso **no se muestra** (no hay con qué comparar).
- **`fetchLauncherUpdate(canal)`** (`utils/Updater.cpp`), bloqueante (llamar desde un hilo):
  1. Pide el último commit de la rama a la **API de GitHub** (trae el mensaje del commit).
  2. Si falla (la API sin cuenta permite solo 60 consultas por hora por IP), usa el **protocolo git**
     (`…/info/refs?service=git-upload-pack`), que no tiene ese límite; ahí no hay mensaje.
  3. Compara con `QTMC_COMMIT`; si el canal elegido no es el instalado, ofrece cambiar de canal.
- **En la interfaz:** *Apariencia → Actualizaciones del launcher*: selector de canal (`channel`), casilla de aviso
  (`notifylauncher`), «Buscar ahora» y «Actualizar ahora». Al abrir, si el aviso está activo, consulta una vez.
- **Actualizar:** abre una terminal (usa `$TERMINAL`, o kitty, foot, alacritty, wezterm, konsole, gnome-terminal,
  xfce4-terminal, xterm) y corre `curl … Install.sh | bash -s -- --branch <canal>`, agregando `--binary` o `--build`
  según el archivo `install-method` (`installMethod()`), para reinstalar igual que la primera vez. El canal pasa por
  `normalizeChannel()`, así que solo puede ser `stable` o `nightly`: nada de los ajustes llega crudo al shell.

Para publicar: se trabaja en `nightly` y se promueve con
`git checkout stable && git merge --ff-only nightly && git push`.

## 15. Registro, diagnóstico y reportes

- **`LogView`**: visor con filtros Info/Avisos/Errores. Clasifica cada línea con expresiones regulares (los stack traces
  heredan el nivel de la línea que los originó). Guarda hasta 20 000 líneas. Tiene el botón **«Subir a mclo.gs»**.
- **Subida a mclo.gs** (`MainWindow::uploadLogToMclogs`): pide confirmación, limpia datos personales
  (`sanitizeForSharing`: carpeta personal, nombres de jugador, servidores e IPs), hace `POST` JSON a
  `https://api.mclo.gs/1/log` y solo acepta como respuesta un enlace `https://mclo.gs/…`. Copia el enlace al portapapeles.
- **`diagnose(salida)`** (`Worker.cpp`): reglas del tipo «si la salida contiene X, explicar Y»: versión de Java
  incorrecta, mods incompatibles o faltantes, módulos duplicados, Mixin, memoria, argumentos de JVM, LWJGL, OpenGL,
  fallo de la JVM, puerto en uso, etc. Para agregar una regla, ver las [recetas](#17-cómo-agregar-cosas-recetas).
- **`bugReportDialog`**: arma un resumen (launcher, SO, Java, perfil, últimos logs) listo para pegar en un issue,
  con la misma limpieza de datos personales.
- **Tiempo de juego:** `gameStarted`/`gameStopped` marcan la sesión; se suma al `Profile` que se usó (se busca por
  carpeta, así que cambiar de perfil durante la partida no confunde) y también se guarda al cerrar el launcher.
- **`Notifier`**: bandeja del sistema, o `notify-send` en Linux si no hay bandeja.

## 16. Interfaz y tema

- **`MainWindow`**: barra lateral (perfil y sus botones, jugador, versión, loader, tiempo jugado, tema oscuro,
  barra de progreso y botón **Jugar**) y pestañas
  **Juego**, **Rendimiento**, **Contenido** (tarjetas), **Mundos y red**, **Apariencia** y **Registro**.
  Se divide en `buildUi` (construye), `connectProfiles`, `connectContent`, `connectPlay` y `connectWorker`
  (conectan señales).
- **Arrastrar y soltar:** `eventFilter` + `handleDrop`. Los `.mrpack` se importan (de a uno); cualquier otra cosa
  (archivos `.jar` o carpetas con `.jar`) se copia a la carpeta `mods/` del perfil con `installLocalMods`. No funciona
  mientras hay una operación en curso.
- **`Theme`**: estilo Fusion con paleta propia (oscuro/claro), color de acento y una hoja QSS de fábrica. Si el usuario
  indica un archivo QSS (`qss`), se agrega **al final** y pisa las reglas de fábrica.
- El ícono de la aplicación se genera por código (`makeAppIcon`).

## 17. Cómo agregar cosas (recetas)

### Agregar un campo al perfil

1. `models/Profile.h`: el campo (con valor por defecto), y en `toJson` / `fromJson` con el mismo valor por defecto
   (**al final**, para no romper perfiles viejos).
2. `MainWindow`: el control, `loadProfile()` (perfil → control) y `storeCurrent()` (control → perfil).
3. Si el `Worker` lo necesita: agregarlo a `Params` **al final** y completar el inicializador **posicional** de `Params`
   en `connectPlay` (si no, el valor queda vacío sin avisar).
4. Si es un control que no debe tocarse jugando, agregarlo a `formBox.ws`.

### Agregar un loader

1. `models/Loader.h`: valor nuevo **al final** de `LoaderKind` y casos en `loaderLabel` / `modrinthLoaders`.
2. Elemento en el combo de `MainWindow::buildUi`.
3. Rama en `Worker::launch` (si es como Forge, un `prepare…` que deje una versión instalada; si es como Fabric, un
   `loadLoader` que mezcle un JSON).
4. Decidir qué hacen el pack de rendimiento, skins y shaders con ese loader (hoy solo Fabric/Quilt).
5. `BugReport.cpp` (lista de nombres) y la importación/exportación de `.mrpack`.

### Agregar una regla de diagnóstico

En `diagnose()` (`core/Worker.cpp`): `if (has("texto de la salida")) r << "- Qué pasa y qué hacer.";`.

### Agregar un diálogo

Una función libre en `ui/Dialogs.cpp` declarada en `Dialogs.h` (patrón actual), o una clase propia si guarda estado y
tiene que seguir viva (como `LocalServerDialog`). El trabajo de red va en `QThread::create`, nunca en el hilo de la
interfaz.

### Probar piezas sueltas sin la interfaz

Las funciones que no tocan widgets (`ForgeLoader`, `mergeVersionJson`, `sanitizeForSharing`, `Updater`) se pueden
probar con un `main` chico enlazado contra los `.o` del proyecto. Para tocar métodos privados de una clase en una prueba:
`#define private public` antes de incluir su encabezado.

## 18. Limitaciones conocidas y pendientes

- **Sin tests automáticos** en el repo.
- **Windows no probado.** Hay código con `#ifdef Q_OS_WIN` (Java, `.rc`, rutas) pero nunca se compiló ni ejecutó allí, y
  no hay flujo de GitHub Actions para generar el `.exe`.
- **Forge/NeoForge:** solo Minecraft ≥ 1.13. Falta la etapa de versiones viejas (Forge 1.12.2, 1.7.10…): su instalador
  no tiene modo sin ventana y arranca con `launchwrapper`.
- **Pack de rendimiento, skins propios y shaders:** solo Fabric/Quilt. Con Forge/NeoForge el launcher lo avisa.
- **Revisión de mods (`checkMods`):** solo entiende `fabric.mod.json`; no analiza `mods.toml`.
- **Forge 1.20.1 con Java 21:** funciona en las pruebas, pero Forge declara Java 17 como oficial; si algún mod se queja,
  el launcher debería preferir 17.
- **AppImage y Flatpak:** no hay. Un intento de AppImage previo no abría y quedó sin resolver. El paquete portable
  (`tar.gz`) es la alternativa actual.
- **Binario precompilado:** solo Linux x86_64. En otras arquitecturas `Install.sh` compila. Si se publica el binario
  después del `push` (el flujo tarda unos minutos), el aviso puede ofrecer una actualización que todavía reinstala el
  commit anterior.
- **API de GitHub:** sin cuenta tiene límite por IP; por eso el respaldo por protocolo git.
- **NeoForge para 1.20.1** usa otro formato de artefacto (`forge`) y no está soportado: usar Forge.
- **Mojang/Forge/NeoForge pueden cambiar** URLs o formatos; las direcciones están en el código
  (`Worker.cpp`, `ForgeLoader.cpp`, `JavaFinder.cpp`, `Updater.cpp`) y no se verifican en vivo al compilar.

## 19. Glosario

| Término | Significado |
|---|---|
| **Instancia** | Carpeta de juego de un perfil (`instances/<slug>/`): mods, mundos, opciones |
| **Manifest** | Lista de todas las versiones de Minecraft que publica Mojang |
| **`inheritsFrom`** | Una versión (p. ej. Forge) que se apoya en otra (la de Minecraft) y solo trae las diferencias |
| **Natives** | Librerías nativas (`.so`/`.dll`) de LWJGL, que se extraen a una carpeta antes de jugar |
| **LWJGL 2 / 3** | Librería gráfica de Minecraft: la 2 hasta la 1.12, la 3 desde la 1.13 |
| **Quick Play** | Argumento (1.20+) para entrar directo a un servidor |
| **Jar mod** | Modificar el `client.jar` mezclándole archivos (mods clásicos de antes de los loaders) |
| **`.mrpack`** | Formato de modpacks de Modrinth |
| **Offline UUID** | Identificador derivado del nombre de usuario (`OfflinePlayer:<nombre>`) cuando no hay cuenta premium |
| **Canal** | Rama de GitHub desde la que se instala y se actualiza el launcher: `stable` o `nightly` |
| **Module path** | Forma en que Java moderno carga módulos; Forge ≥ 1.17 lo usa y por eso importa `version_name` |
