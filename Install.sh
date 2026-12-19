#!/usr/bin/env bash
set -euo pipefail

REPO_URL="https://github.com/nach0-bit/QtMClauncher"
DEST="$HOME/.local/opt/qtmclauncher"
BIN_LINK="$HOME/.local/bin/qtmclauncher"
DESK="$HOME/.local/share/applications/qtmclauncher.desktop"

BRANCH="stable"
REMOVE=0
while [ $# -gt 0 ]; do
    case "$1" in
        --remove) REMOVE=1 ;;
        --branch) shift; BRANCH="${1:-}" ;;
        --branch=*) BRANCH="${1#--branch=}" ;;
        -h|--help)
            echo "Uso: Install.sh [--branch stable|nightly] [--remove]"
            echo "  --branch   canal a instalar (por defecto: stable)"
            echo "  --remove   desinstala el launcher (no toca tus mundos ni perfiles)"
            exit 0 ;;
        *) echo "Opción desconocida: $1 (probá --help)"; exit 1 ;;
    esac
    shift
done

case "$BRANCH" in
    stable|nightly) ;;
    *) echo "Canal inválido: '$BRANCH'. Usá stable o nightly."; exit 1 ;;
esac

if [ "$REMOVE" -eq 1 ]; then
    rm -rf "$DEST" "$BIN_LINK" "$DESK"
    update-desktop-database "$HOME/.local/share/applications" 2>/dev/null || true
    echo "Desinstalado. (Tus mundos y perfiles en ~/.local/share/qtmclauncher no se tocaron.)"
    exit 0
fi

TMP_DIR=$(mktemp -d)
cleanup() { rm -rf "$TMP_DIR"; }
trap cleanup EXIT

SUDO=""
if [ "$(id -u)" -ne 0 ]; then
    command -v sudo >/dev/null 2>&1 && SUDO="sudo" || { echo "Necesitás root o sudo."; exit 1; }
    $SUDO -v || { echo "No se pudo autenticar con sudo."; exit 1; }
    ( while true; do $SUDO -n true 2>/dev/null; sleep 50; kill -0 "$$" 2>/dev/null || exit; done ) &
fi

log() { printf '\n\033[1;32m==> %s\033[0m\n' "$*"; }

log "Instalando dependencias en tu distribución..."
if command -v dnf >/dev/null 2>&1; then
    $SUDO dnf install -y git gcc-c++ cmake make qt6-qtbase-devel unzip openal-soft mesa-libGL libXxf86vm libXrandr libXcursor libXi libX11 libXext
elif command -v apt-get >/dev/null 2>&1; then
    $SUDO apt-get update
    $SUDO apt-get install -y git build-essential cmake qt6-base-dev unzip libopenal1 libgl1 libxxf86vm1 libxrandr2 libxcursor1 libxi6 libx11-6 libxext6
elif command -v pacman >/dev/null 2>&1; then
    $SUDO pacman -S --needed --noconfirm git base-devel cmake qt6-base unzip xdg-utils openal mesa libxxf86vm libxrandr libxcursor libxi libx11 libxext
elif command -v zypper >/dev/null 2>&1; then
    $SUDO zypper --non-interactive install git gcc-c++ cmake make qt6-base-devel unzip openal-soft Mesa-libGL1 libXxf86vm1 libXrandr2 libXcursor1 libXi6 libX11-6 libXext6
else
    echo "Gestor no soportado. Instalá a mano: git, g++, cmake, qt6-base-devel, unzip y librerías X11/OpenAL."
    exit 1
fi

log "Descargando código fuente (canal $BRANCH)..."
git clone --depth 1 --branch "$BRANCH" "$REPO_URL" "$TMP_DIR/repo" || { echo "No pude clonar la rama '$BRANCH'. ¿Existe en el repo?"; exit 1; }
cd "$TMP_DIR/repo"
COMMIT="$(git rev-parse HEAD)"

log "Compilando optimizado para tu CPU (-O3 -march=native)..."
cmake -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS="-O3 -march=native" -DQTMC_COMMIT="$COMMIT" -DQTMC_CHANNEL="$BRANCH"
cmake --build build -j"$(nproc)"

log "Instalando en $DEST..."
mkdir -p "$DEST" "$HOME/.local/bin" "$HOME/.local/share/applications"
install -m 755 build/qtmclauncher "$DEST/qtmclauncher"
[ -f qtmclauncher.png ] && install -m 644 qtmclauncher.png "$DEST/qtmclauncher.png"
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
log "¡Listo! Canal $BRANCH, commit ${COMMIT:0:7}. Abrilo desde el menú de aplicaciones o ejecutando 'qtmclauncher'."
