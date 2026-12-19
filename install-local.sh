#!/usr/bin/env bash
# Instala el launcher compilado en tu usuario y crea el ícono en el menú de aplicaciones (sin AppImage).
# Uso: ./install-local.sh            -> instala
#      ./install-local.sh --remove   -> desinstala
set -euo pipefail
cd "$(dirname "$(readlink -f "$0")")"
DEST="$HOME/.local/opt/qtmclauncher"
DESK="$HOME/.local/share/applications/qtmclauncher.desktop"

if [ "${1:-}" = "--remove" ]; then
    rm -rf "$DEST" "$DESK"
    update-desktop-database "$HOME/.local/share/applications" 2>/dev/null || true
    echo "Desinstalado. (Tus datos en ~/.local/share/qtmclauncher no se tocaron.)"
    exit 0
fi

BIN=""
for c in build/qtmclauncher build-appimage/qtmclauncher; do
    if [ -x "$c" ]; then BIN="$c"; break; fi
done
[ -n "$BIN" ] || { echo "Primero compilá:  cmake -B build && cmake --build build -j\$(nproc)"; exit 1; }

mkdir -p "$DEST" "$HOME/.local/share/applications"
install -m 755 "$BIN" "$DEST/qtmclauncher"
install -m 644 qtmclauncher.png "$DEST/qtmclauncher.png"
cat > "$DESK" <<DESKTOP
[Desktop Entry]
Type=Application
Name=QtMC Launcher
Comment=Launcher de Minecraft (offline) con Fabric
Exec=$DEST/qtmclauncher
Icon=$DEST/qtmclauncher.png
Categories=Game;
Terminal=false
DESKTOP
update-desktop-database "$HOME/.local/share/applications" 2>/dev/null || true
echo "Listo: buscá 'QtMC Launcher' en el menú de aplicaciones."
echo "Después de recompilar, volvé a correr ./install-local.sh para actualizar."
