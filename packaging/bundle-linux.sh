#!/usr/bin/env bash
# Arma el paquete portable de Linux: el binario + las librerías de Qt y sus plugins, todo en una carpeta que se puede
# copiar y ejecutar en cualquier distribución reciente (no hace falta tener Qt instalado).
#
# Uso:  packaging/bundle-linux.sh <binario> <carpeta-de-salida> [carpeta-de-plugins-de-Qt]
# Deja en <carpeta-de-salida>:  qtmclauncher-linux-<arquitectura>.tar.gz  y  su .sha256
#
# Qué se incluye y qué no:
#   - SÍ: libQt6*, ICU, libxkbcommon y los libxcb-* auxiliares (el plugin de X11 los necesita y muchas distros no los traen).
#   - NO: glibc, libstdc++, OpenGL/EGL/DRM (son del driver de video), ni las librerías base de X11/fuentes/glib/dbus.
#     Esas tienen que ser las de cada sistema: mezclar las propias con los drivers de video suele romper el arranque.
set -euo pipefail

BIN="${1:?Falta el binario (ej: build/qtmclauncher)}"
OUT="${2:?Falta la carpeta de salida}"
PLUGINS="${3:-}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
ARCH="$(uname -m)"
NAME="qtmclauncher"
STAGE="$OUT/stage/$NAME"
TARBALL="$OUT/$NAME-linux-$ARCH.tar.gz"

die() { echo "ERROR: $*" >&2; exit 1; }
command -v patchelf >/dev/null || die "Falta patchelf (apt install patchelf)."
[ -x "$BIN" ] || die "No existe el binario: $BIN"

# Dónde están los plugins de Qt
if [ -z "$PLUGINS" ]; then
    if [ -n "${QT_ROOT_DIR:-}" ] && [ -d "$QT_ROOT_DIR/plugins" ]; then PLUGINS="$QT_ROOT_DIR/plugins"
    else
        for q in qtpaths6 qmake6 qmake; do
            command -v "$q" >/dev/null || continue
            if [ "$q" = qtpaths6 ]; then PLUGINS="$($q --plugin-dir 2>/dev/null || true)"; else PLUGINS="$($q -query QT_INSTALL_PLUGINS 2>/dev/null || true)"; fi
            [ -d "$PLUGINS" ] && break
        done
    fi
fi
[ -d "$PLUGINS" ] || die "No encuentro la carpeta de plugins de Qt. Pasala como tercer argumento."
echo "Plugins de Qt: $PLUGINS"

# true si la librería la tiene que poner el sistema (ver el encabezado)
is_system_lib() {
    case "$(basename "$1")" in
        ld-linux*|linux-vdso*|libc.so*|libm.so*|libdl.so*|libpthread.so*|librt.so*|libutil.so*|libresolv.so*|libnsl.so*|libnss_*|libanl.so*|libmvec.so*|libthread_db.so*|libBrokenLocale.so*) return 0 ;;
        libstdc++.so*|libgcc_s.so*) return 0 ;;
        libGL.so*|libGLX.so*|libGLdispatch.so*|libEGL.so*|libOpenGL.so*|libGLESv2.so*|libdrm.so*|libgbm.so*|libvulkan.so*|libglapi.so*) return 0 ;;
        libX11.so*|libX11-xcb.so*|libxcb.so*|libXau.so*|libXdmcp.so*|libXext.so*|libXrender.so*|libXfixes.so*|libXi.so*) return 0 ;;
        libfontconfig.so*|libfreetype.so*|libharfbuzz*|libglib-2.0.so*|libgobject-2.0.so*|libgio-2.0.so*|libgmodule-2.0.so*|libgthread-2.0.so*) return 0 ;;
        libdbus-1.so*|libsystemd.so*|libz.so*|libpng*|libexpat.so*|libffi.so*|libpcre*|libselinux.so*|libmount.so*|libblkid.so*|libuuid.so*|libcap.so*|libzstd.so*|libbz2.so*|liblzma.so*|libbrotli*|libgraphite2.so*|libwayland-*|libasound.so*|libgcrypt.so*|libgpg-error.so*|libsharpyuv.so*) return 0 ;;
    esac
    return 1
}

rm -rf "$OUT/stage"
mkdir -p "$STAGE/lib" "$STAGE/plugins"
cp "$BIN" "$STAGE/$NAME"

# Plugins: solo los que usa el launcher (cada uno puede ser una carpeta entera o archivos sueltos)
copy_plugin() {
    local dir="$1"; shift
    [ -d "$PLUGINS/$dir" ] || return 0
    mkdir -p "$STAGE/plugins/$dir"
    if [ $# -eq 0 ]; then cp -a "$PLUGINS/$dir/." "$STAGE/plugins/$dir/"
    else for f in "$@"; do [ -e "$PLUGINS/$dir/$f" ] && cp -a "$PLUGINS/$dir/$f" "$STAGE/plugins/$dir/"; done; fi
    return 0
}
copy_plugin platforms libqxcb.so libqwayland-generic.so libqwayland-egl.so libqoffscreen.so libqminimal.so
copy_plugin xcbglintegrations
copy_plugin platformthemes libqxdgdesktopportal.so
copy_plugin platforminputcontexts libcomposeplatforminputcontextplugin.so libibusplatforminputcontextplugin.so
copy_plugin imageformats libqpng.so libqjpeg.so libqgif.so libqico.so libqsvg.so
copy_plugin iconengines libqsvgicon.so
copy_plugin tls
copy_plugin wayland-decoration-client
copy_plugin wayland-graphics-integration-client
copy_plugin wayland-shell-integration
[ -f "$STAGE/plugins/platforms/libqxcb.so" ] || die "Falta el plugin libqxcb.so: ¿Qt compilado sin soporte de X11?"

# Dependencias (ldd, que ya incluye las indirectas) del binario y de cada plugin
declare -A seen=()
add_deps() {
    local out line path
    out="$(ldd "$1" 2>&1)" || die "ldd falló con $1"
    if grep -q "not found" <<<"$out"; then echo "$out" | grep "not found" >&2; die "Dependencias sin resolver en $1"; fi
    while read -r line; do
        path="$(awk '/=> \//{print $3}' <<<"$line")"
        [ -n "$path" ] || continue
        is_system_lib "$path" && continue
        [ -n "${seen[$(basename "$path")]:-}" ] && continue
        seen[$(basename "$path")]="$path"
        cp -L "$path" "$STAGE/lib/$(basename "$path")"
    done <<<"$out"
}
add_deps "$BIN"
while IFS= read -r -d '' so; do add_deps "$so"; done < <(find "$STAGE/plugins" -name '*.so' -print0)

# RUNPATH: el binario busca en lib/; las librerías en su propia carpeta; los plugins en ../../lib (como en una instalación de Qt)
patchelf --set-rpath '$ORIGIN/lib' "$STAGE/$NAME"
for f in "$STAGE"/lib/*.so*; do
    [ -L "$f" ] && continue
    [ -z "$(patchelf --print-rpath "$f" 2>/dev/null)" ] && patchelf --set-rpath '$ORIGIN' "$f"
done
while IFS= read -r -d '' so; do
    [ -z "$(patchelf --print-rpath "$so" 2>/dev/null)" ] && patchelf --set-rpath '$ORIGIN/../../lib' "$so"
done < <(find "$STAGE/plugins" -name '*.so' -print0)

# Qt busca qt.conf junto al ejecutable: así encuentra sus plugins sin variables de entorno
printf '[Paths]\nPrefix = .\nPlugins = plugins\n' > "$STAGE/qt.conf"
[ -f "$ROOT/qtmclauncher.png" ] && cp "$ROOT/qtmclauncher.png" "$STAGE/qtmclauncher.png"
cat > "$STAGE/LEEME.txt" <<'TXT'
QtMC Launcher - paquete portable (Linux)

Ejecutar:   ./qtmclauncher
Version:    ./qtmclauncher --version

Trae adentro Qt y sus plugins; no hace falta tener Qt instalado.
Lo que SI tiene que haber en el sistema:
  - glibc 2.35 o mas nueva (Ubuntu 22.04, Debian 12, Fedora 36, Arch...) y libstdc++
  - un servidor grafico (X11 o Wayland) y OpenGL (los drivers de tu placa de video)
  - unzip y OpenAL (Minecraft los usa), y OpenSSL (libssl) para las descargas
Instalacion recomendada: el comando del README (Install.sh), que ademas crea el acceso directo.
TXT

( cd "$OUT/stage" && tar -czf "$TARBALL" "$NAME" )
( cd "$OUT" && sha256sum "$(basename "$TARBALL")" > "$(basename "$TARBALL").sha256" )
rm -rf "$OUT/stage"
echo "Listo: $TARBALL ($(du -h "$TARBALL" | cut -f1))"
