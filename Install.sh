#!/usr/bin/env bash
# Instalador de QtMC Launcher. Dos formas de instalarlo:
#   - Binario precompilado: rápido, no compila nada y casi nunca pide root. Trae Qt adentro.
#   - Compilar en tu PC: optimizado para tu CPU (-O3 -march=native); instala dependencias y tarda varios minutos.
set -euo pipefail

REPO="nach0-bit/QtMClauncher"
REPO_URL="https://github.com/$REPO"
DEST="$HOME/.local/opt/qtmclauncher"
BIN_LINK="$HOME/.local/bin/qtmclauncher"
DESK="$HOME/.local/share/applications/qtmclauncher.desktop"

BRANCH="stable"
REMOVE=0
METHOD=""      # binary | build | (vacío = preguntar)
EXPLICIT=0     # 1 si el método lo eligieron con --binary / --build
DEPS=1

usage() {
    cat <<'TXT'
Uso: Install.sh [--branch stable|nightly] [--binary | --build] [--no-deps] [--remove]
  --branch   canal a instalar (por defecto: stable)
  --binary   instala el binario precompilado (rápido, no compila nada)
  --build    compila en tu PC (optimizado para tu CPU; tarda varios minutos)
             sin ninguno de los dos, el instalador te pregunta
  --no-deps  no instala paquetes del sistema
  --remove   desinstala el launcher (no toca tus mundos ni perfiles)
TXT
}

while [ $# -gt 0 ]; do
    case "$1" in
        --remove) REMOVE=1 ;;
        --branch) shift; BRANCH="${1:-}" ;;
        --branch=*) BRANCH="${1#--branch=}" ;;
        --binary) METHOD="binary"; EXPLICIT=1 ;;
        --build|--source) METHOD="build"; EXPLICIT=1 ;;
        --no-deps) DEPS=0 ;;
        -h|--help) usage; exit 0 ;;
        *) echo "Opción desconocida: $1 (probá --help)"; exit 1 ;;
    esac
    shift
done

case "$BRANCH" in
    stable|nightly) ;;
    *) echo "Canal inválido: '$BRANCH'. Usá stable o nightly."; exit 1 ;;
esac

if [ "$REMOVE" -eq 1 ]; then
    rm -rf "$DEST" "$DEST.new" "$DEST.old" "$BIN_LINK" "$DESK"
    update-desktop-database "$HOME/.local/share/applications" 2>/dev/null || true
    echo "Desinstalado. (Tus mundos y perfiles en ~/.local/share/qtmclauncher no se tocaron.)"
    exit 0
fi

TMP_DIR=$(mktemp -d)
trap 'rm -rf "$TMP_DIR"' EXIT

log()  { printf '\n\033[1;32m==> %s\033[0m\n' "$*"; }
warn() { printf '\033[1;33m!! %s\033[0m\n' "$*" >&2; }
have() { command -v "$1" >/dev/null 2>&1; }

# ---------------------------------------------------------------------------------------------------------------------
# sudo (solo si hace falta instalar paquetes). Con "largo" mantiene viva la sesión durante una compilación.
SUDO=""
setup_sudo() {
    SUDO=""
    if [ "$(id -u)" -ne 0 ]; then
        have sudo || { warn "Hace falta root o sudo para instalar paquetes."; return 1; }
        SUDO="sudo"
        $SUDO -v || { warn "No se pudo autenticar con sudo."; return 1; }
        if [ "${1:-}" = "largo" ]; then
            ( while true; do $SUDO -n true 2>/dev/null; sleep 50; kill -0 "$$" 2>/dev/null || exit; done ) &
        fi
    fi
}

# Librerías que Minecraft y el launcher usan al ejecutarse (el modo "compilar" instala además las de desarrollo).
install_runtime_packages() {
    if have dnf; then
        $SUDO dnf install -y unzip openal-soft mesa-libGL libXxf86vm libXrandr libXcursor libXi libX11 libXext fontconfig freetype openssl-libs
    elif have apt-get; then
        $SUDO apt-get update
        $SUDO apt-get install -y unzip libopenal1 libgl1 libxxf86vm1 libxrandr2 libxcursor1 libxi6 libx11-6 libxext6 libfontconfig1 libfreetype6 libssl3
    elif have pacman; then
        $SUDO pacman -S --needed --noconfirm unzip xdg-utils openal mesa libxxf86vm libxrandr libxcursor libxi libx11 libxext fontconfig freetype2 openssl
    elif have zypper; then
        $SUDO zypper --non-interactive install unzip openal-soft Mesa-libGL1 libXxf86vm1 libXrandr2 libXcursor1 libXi6 libX11-6 libXext6 fontconfig libfreetype6 libopenssl3
    else
        return 1
    fi
}

runtime_deps_missing() {
    have unzip || return 0
    local out=""
    if out="$( { /sbin/ldconfig -p || ldconfig -p; } 2>/dev/null )" && [ -n "$out" ]; then
        grep -q 'libopenal\.so' <<<"$out" || return 0
    fi
    return 1
}

# ---------------------------------------------------------------------------------------------------------------------
# Elegir el método
choose_method() {
    [ -n "$METHOD" ] && return 0
    if [ "$(uname -m)" != "x86_64" ]; then
        METHOD="build"
        log "Este equipo es $(uname -m) y el binario precompilado es solo para x86_64: se compila en tu PC."
        return 0
    fi
    # Con "curl | bash" la entrada estándar es el propio script, así que la respuesta se lee de la terminal.
    if ( : </dev/tty ) 2>/dev/null; then
        {
            printf '\n\033[1m¿Cómo querés instalar QtMC Launcher?\033[0m\n'
            printf '  1) Binario precompilado  (rápido, no compila nada)           [recomendado]\n'
            printf '  2) Compilar en tu PC     (optimizado para tu CPU; tarda varios minutos)\n'
            printf 'Elegí 1 o 2 [1]: '
        } >/dev/tty
        local ans=""
        read -r ans </dev/tty || ans=""
        case "$ans" in 2|c|C|compilar) METHOD="build" ;; *) METHOD="binary" ;; esac
    else
        METHOD="binary"
        log "No hay terminal para preguntar: se usa el binario precompilado (con --build compilás en tu PC)."
    fi
}

# ---------------------------------------------------------------------------------------------------------------------
# Instalación del binario precompilado. Devuelve 1 si algo sale mal (el que llama decide si compila en su lugar).
SMOKE_OUT=""
smoke_test() {  # $1 = carpeta con el paquete ya extraído
    if ! SMOKE_OUT="$("$1/qtmclauncher" --version 2>&1)"; then
        warn "El binario precompilado no arranca en este sistema:"
        sed 's/^/    /' <<<"$SMOKE_OUT" >&2
        return 1
    fi
    if ! grep -q 'SSL: *yes' <<<"$SMOKE_OUT"; then
        warn "Qt no encontró OpenSSL (libssl): el launcher no podría descargar nada."
        return 1
    fi
    return 0
}

install_binary() {
    local base file stage
    base="${QTMC_BIN_BASE:-$REPO_URL/releases/download/bin-$BRANCH}"
    file="qtmclauncher-linux-$(uname -m).tar.gz"
    for t in curl tar sha256sum; do have "$t" || { warn "Falta '$t'."; return 1; }; done

    if [ "$DEPS" -eq 1 ] && runtime_deps_missing; then
        log "Faltan unzip u OpenAL (los usa Minecraft): los instalo con el gestor de paquetes..."
        if setup_sudo corto && install_runtime_packages; then :; else
            warn "No pude instalarlos. Instalá a mano: unzip y OpenAL (más las librerías de X11 y OpenGL)."
        fi
    fi

    log "Descargando el binario precompilado (canal $BRANCH)..."
    curl -fL --retry 3 --progress-bar -o "$TMP_DIR/$file" "$base/$file" || { warn "No pude descargar $base/$file"; return 1; }
    curl -fsSL --retry 3 -o "$TMP_DIR/$file.sha256" "$base/$file.sha256" || { warn "No pude descargar la suma de verificación."; return 1; }
    ( cd "$TMP_DIR" && sha256sum -c "$file.sha256" >/dev/null 2>&1 ) || { warn "La suma SHA-256 no coincide: el archivo está dañado o incompleto."; return 1; }
    echo "Verificado (SHA-256)."

    mkdir -p "$(dirname "$DEST")"
    stage="$DEST.new"
    rm -rf "$stage"; mkdir -p "$stage"
    tar -xzf "$TMP_DIR/$file" -C "$stage" --strip-components=1 || { warn "No pude extraer el paquete."; rm -rf "$stage"; return 1; }
    smoke_test "$stage" || { rm -rf "$stage"; return 1; }

    # Se reemplaza la carpeta entera; si el launcher está abierto sigue con los archivos viejos hasta que lo reinicies.
    rm -rf "$DEST.old"
    [ -d "$DEST" ] && mv "$DEST" "$DEST.old"
    mv "$stage" "$DEST"
    rm -rf "$DEST.old"
    COMMIT="$(awk '/commit:/{print $2}' <<<"$SMOKE_OUT")"
    return 0
}

# ---------------------------------------------------------------------------------------------------------------------
# Instalación compilando en la PC
install_source() {
    if [ "$DEPS" -eq 1 ]; then
        setup_sudo largo || exit 1
        log "Instalando dependencias en tu distribución..."
        if have dnf; then
            $SUDO dnf install -y git gcc-c++ cmake make qt6-qtbase-devel unzip openal-soft mesa-libGL libXxf86vm libXrandr libXcursor libXi libX11 libXext
        elif have apt-get; then
            $SUDO apt-get update
            $SUDO apt-get install -y git build-essential cmake qt6-base-dev unzip libopenal1 libgl1 libxxf86vm1 libxrandr2 libxcursor1 libxi6 libx11-6 libxext6
        elif have pacman; then
            $SUDO pacman -S --needed --noconfirm git base-devel cmake qt6-base unzip xdg-utils openal mesa libxxf86vm libxrandr libxcursor libxi libx11 libxext
        elif have zypper; then
            $SUDO zypper --non-interactive install git gcc-c++ cmake make qt6-base-devel unzip openal-soft Mesa-libGL1 libXxf86vm1 libXrandr2 libXcursor1 libXi6 libX11-6 libXext6
        else
            echo "Gestor no soportado. Instalá a mano: git, g++, cmake, qt6-base-devel, unzip y librerías X11/OpenAL."
            exit 1
        fi
    fi

    log "Descargando código fuente (canal $BRANCH)..."
    git clone --depth 1 --branch "$BRANCH" "$REPO_URL" "$TMP_DIR/repo" || { echo "No pude clonar la rama '$BRANCH'. ¿Existe en el repo?"; exit 1; }
    cd "$TMP_DIR/repo"
    COMMIT="$(git rev-parse HEAD)"

    log "Compilando optimizado para tu CPU (-O3 -march=native)..."
    cmake -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS="-O3 -march=native" -DQTMC_COMMIT="$COMMIT" -DQTMC_CHANNEL="$BRANCH"
    cmake --build build -j"$(nproc)"

    log "Instalando en $DEST..."
    mkdir -p "$DEST"
    install -m 755 build/qtmclauncher "$DEST/qtmclauncher"
    [ -f qtmclauncher.png ] && install -m 644 qtmclauncher.png "$DEST/qtmclauncher.png"
    return 0
}

# ---------------------------------------------------------------------------------------------------------------------
COMMIT=""
choose_method

if [ "$METHOD" = "binary" ]; then
    if install_binary; then
        INSTALLED="binary"
    elif [ "$EXPLICIT" -eq 1 ]; then
        echo "No se pudo instalar el binario precompilado. Podés probar con --build para compilar en tu PC."
        exit 1
    else
        warn "No se pudo usar el binario precompilado: se compila en tu PC."
        METHOD="build"
    fi
fi
if [ "$METHOD" = "build" ]; then
    install_source
    INSTALLED="source"
fi

# Acceso directo y registro de cómo se instaló (el aviso de actualizaciones del launcher lo usa para reinstalar igual)
mkdir -p "$HOME/.local/bin" "$HOME/.local/share/applications"
echo "$INSTALLED" > "$DEST/install-method"
ln -sf "$DEST/qtmclauncher" "$BIN_LINK"
cat > "$DESK" <<DESKTOP
[Desktop Entry]
Type=Application
Name=QtMC Launcher
Comment=Launcher de Minecraft ultra optimizado
Exec=$DEST/qtmclauncher
Icon=$DEST/qtmclauncher.png
Categories=Game;
Terminal=false
DESKTOP
update-desktop-database "$HOME/.local/share/applications" 2>/dev/null || true

if [ "$INSTALLED" = "binary" ]; then DESC="binario precompilado"; else DESC="compilado en tu PC"; fi
log "¡Listo! Canal $BRANCH, $DESC, commit ${COMMIT:0:7}. Abrilo desde el menú de aplicaciones o ejecutando 'qtmclauncher'."
