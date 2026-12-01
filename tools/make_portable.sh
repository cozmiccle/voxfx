#!/usr/bin/env bash
# Builds a self-contained portable bundle: dist/voxfx-<version>-linux-x86_64.tar.gz
#
#   voxfx-<version>/
#     voxfx            launcher (run this)
#     install.sh       adds voxfx to the app menu (~/.local, no root needed)
#     uninstall.sh
#     START-HERE.txt
#     bin/  lib/  plugins/  share/
#
# Bundled: Qt 6 (+ Wayland, X11, TLS, portal plugins), ICU, libsndfile and codecs,
# soxr, libebur128, libevdev, xcb-util libs, and a small libproxy stand-in.
# Taken from the user's system (see SYSTEM_LIBS): glibc/libstdc++, graphics
# drivers, core X11/Wayland/xkb, fonts, D-Bus, systemd, GLib, PipeWire, ALSA,
# OpenSSL/GnuTLS/Kerberos and other base libraries.
#
# Uses only standard tools (cmake, cc, ldd, readelf, patchelf, cp, tar). Build on the oldest distro you
# want to support; the script prints the minimum glibc at the end.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
VERSION=$(sed -n 's/^project(voxfx VERSION \([0-9.]*\).*/\1/p' "$ROOT/CMakeLists.txt")
BUILD="$ROOT/build-portable"
STAGE="$BUILD/stage"
NAME="voxfx-$VERSION"
OUT="$ROOT/dist/$NAME"
QT_PLUGINS=${QT_PLUGINS:-$(qmake6 -query QT_INSTALL_PLUGINS 2>/dev/null || echo /usr/lib/x86_64-linux-gnu/qt6/plugins)}

echo "==> building"
cmake -S "$ROOT" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DVOXFX_BUILD_TESTS=OFF \
      -DVOXFX_PORTABLE=ON -DCMAKE_INSTALL_PREFIX=/usr >/dev/null
cmake --build "$BUILD" --target voxfx
rm -rf "$STAGE" "$OUT"
DESTDIR="$STAGE" cmake --install "$BUILD" >/dev/null

echo "==> laying out $OUT"
mkdir -p "$OUT/bin" "$OUT/lib" "$OUT/plugins"
cp "$STAGE/usr/bin/voxfx" "$OUT/bin/"
strip --strip-unneeded "$OUT/bin/voxfx"
cp -r "$STAGE/usr/share" "$OUT/share"
cp "$ROOT/packaging/portable/voxfx" "$ROOT/packaging/portable/install.sh" \
   "$ROOT/packaging/portable/uninstall.sh" "$ROOT/packaging/portable/START-HERE.txt" "$OUT/"
chmod +x "$OUT/voxfx" "$OUT/install.sh" "$OUT/uninstall.sh"
sed -i "s/@VERSION@/$VERSION/g" "$OUT/START-HERE.txt"
printf '[Paths]\nPrefix = ..\nPlugins = plugins\nLibraries = lib\n' > "$OUT/bin/qt.conf"

# Qt plugins the app needs.
for dir in platforms wayland-shell-integration wayland-decoration-client \
           wayland-graphics-integration-client xcbglintegrations platformthemes \
           platforminputcontexts imageformats tls networkinformation iconengines; do
    [ -d "$QT_PLUGINS/$dir" ] || continue
    mkdir -p "$OUT/plugins/$dir"
    cp "$QT_PLUGINS/$dir"/*.so "$OUT/plugins/$dir/" 2>/dev/null || true
done
# Drop plugins we don't want (pull in unrelated stacks or are for embedded use).
rm -f "$OUT"/plugins/platforms/lib{qeglfs,qlinuxfb,qminimalegl,qvkkhrdisplay,qvnc}.so \
      "$OUT"/plugins/platformthemes/libqgtk3.so

# Libraries taken from the user's system: an explicit list of exact sonames
# (versions after ".so" are free). Everything else that's needed gets bundled.
# Only list libraries every current desktop distro (incl. Fedora Atomic /
# Bazzite, Ubuntu 24.04+, Arch) ships in its base install.
SYSTEM_LIBS='^(ld-linux-x86-64|libc|libm|libdl|librt|libpthread|libresolv|libutil|libanl|libstdc\+\+|libgcc_s|'\
'libGL|libGLX|libGLdispatch|libGLESv2|libEGL|libOpenGL|libgbm|libdrm|libvulkan|'\
'libX11|libX11-xcb|libXext|libXrender|libXi|libXfixes|libXau|libXdmcp|libICE|libSM|'\
'libxcb|libxcb-(glx|randr|render|shape|shm|sync|xfixes|xkb|xinput|dri2|dri3|present)|'\
'libxkbcommon|libwayland-(client|cursor|egl)|'\
'libfontconfig|libfreetype|libharfbuzz|libgraphite2|libpng16|libbrotlicommon|libbrotlidec|'\
'libz|libzstd|liblzma|libbz2|liblz4|libexpat|libffi|libuuid|'\
'libdbus-1|libsystemd|libudev|libcap|libgcrypt|libgpg-error|libselinux|libmount|libblkid|'\
'libglib-2\.0|libgobject-2\.0|libgio-2\.0|libgmodule-2\.0|libgthread-2\.0|libpcre2-8|'\
'libpipewire-0\.3|libasound|'\
'libssl|libcrypto|libgnutls|libnettle|libhogweed|libgmp|libtasn1|libp11-kit|libidn2|libunistring|'\
'libkrb5|libk5crypto|libcom_err|libkeyutils|libkrb5support|libgssapi_krb5)\.so(\.[0-9]+)*$'
is_system() { echo "$1" | grep -Eq "$SYSTEM_LIBS"; }

# Our own libproxy stand-in (see packaging/portable/libproxy_stub.c): Qt only
# needs three functions, the real library drags in curl, a JS engine and more.
cc -O2 -shared -fPIC -Wl,-soname,libproxy.so.1 \
   -Wl,--version-script="$ROOT/packaging/portable/libproxy_stub.map" \
   -o "$OUT/lib/libproxy.so.1" "$ROOT/packaging/portable/libproxy_stub.c"

# Copy the direct non-system dependencies of the binary and the plugins, and
# recursively of what we copy. Dependencies of *system* libraries are left to
# the system. Libraries already in lib/ (like the stub) are kept.
copy_deps() {
    local f=$1 map
    map=$(ldd "$f" 2>/dev/null | awk '/=> \// {print $1, $3}')
    readelf -d "$f" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p' | while read -r soname; do
        is_system "$soname" && continue
        [ -e "$OUT/lib/$soname" ] && continue
        path=$(echo "$map" | awk -v n="$soname" '$1 == n {print $2}')
        if [ -z "$path" ]; then echo "cannot find $soname (needed by $f)"; exit 1; fi
        cp -L "$path" "$OUT/lib/$soname"
        copy_deps "$OUT/lib/$soname"
    done
}
copy_deps "$OUT/bin/voxfx"
find "$OUT/plugins" -name '*.so' | while read -r p; do copy_deps "$p"; done
find "$OUT/lib" "$OUT/plugins" -name '*.so*' -exec strip --strip-unneeded {} + 2>/dev/null || true

# Some distro libraries carry an absolute search path (e.g. Ubuntu's libproxy
# points at /usr/lib/x86_64-linux-gnu/libproxy). A library with its own RUNPATH
# ignores the executable's, so make every bundled library look next to itself.
find "$OUT/lib" -maxdepth 1 -name '*.so*' -type f -exec patchelf --set-rpath '$ORIGIN' {} \;
find "$OUT/plugins" -name '*.so' -type f -exec patchelf --set-rpath '$ORIGIN/../../lib' {} \;

echo "==> checking"
# Every library the bundle needs must be either bundled or on the system list.
needed_from_system=$(for f in "$OUT/bin/voxfx" $(find "$OUT/lib" "$OUT/plugins" -name '*.so*' -type f); do
        readelf -d "$f" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p'
    done | sort -u | while read -r n; do [ -e "$OUT/lib/$n" ] || echo "$n"; done)
unlisted=$(echo "$needed_from_system" | while read -r n; do [ -n "$n" ] && ! is_system "$n" && echo "$n"; done || true)
if [ -n "$unlisted" ]; then
    echo "needed but neither bundled nor on the system list:"; echo "$unlisted"; exit 1
fi
echo "   from the system: $(echo $needed_from_system)"
missing=$(LD_LIBRARY_PATH= ldd "$OUT/bin/voxfx" | grep "not found" || true)
[ -z "$missing" ] || { echo "unresolved libraries:"; echo "$missing"; exit 1; }
# Clean-room check: hide this machine's copies of everything we bundle (and its
# Qt plugin dir), then make sure every bundled binary still resolves. This catches
# libraries that only load because the build machine happens to have them.
# Needs root + unshare (skipped otherwise).
cleanroom_check() {
    if [ "$(id -u)" != 0 ] || ! command -v unshare >/dev/null; then
        echo "   (skipping clean-room check: needs root and unshare)"; return 0
    fi
    unshare -m bash -s "$OUT" /usr/lib/x86_64-linux-gnu $(ls "$OUT/lib") <<'EOS'
set -e
OUT=$1; SYS=$2; shift 2
work=$(mktemp -d)
mkdir "$work/orig" "$work/view"
mount --bind "$SYS" "$work/orig"
for f in "$work"/orig/*; do
    n=$(basename "$f")
    case " $* qt6 libproxy " in *" $n "*) continue ;; esac
    ln -s "$f" "$work/view/$n"
done
mount --bind "$work/view" "$SYS"
fail=0
for f in "$OUT/bin/voxfx" $(find "$OUT/lib" "$OUT/plugins" -name '*.so*' -type f); do
    if ldd "$f" 2>&1 | grep -q "not found"; then
        echo "   $f:"; ldd "$f" | grep "not found"; fail=1
    fi
done
exit $fail
EOS
}
cleanroom_check || { echo "clean-room check failed: the bundle depends on files only this machine has"; exit 1; }
qtcore=$(realpath "$(ldd "$OUT/bin/voxfx" | awk '/libQt6Core/ {print $3}')")
case "$qtcore" in "$OUT"/lib/*) ;; *) echo "Qt is not loaded from the bundle ($qtcore)"; exit 1 ;; esac
GLIBC=$( (find "$OUT/bin/voxfx" "$OUT/lib" "$OUT/plugins" -type f -name 'voxfx' -o -type f -name '*.so*' \
          | xargs objdump -T 2>/dev/null || true) | grep -o 'GLIBC_[0-9.]*' | sort -Vu | tail -1)

mkdir -p "$ROOT/dist"
tar -C "$ROOT/dist" -czf "$ROOT/dist/$NAME-linux-x86_64.tar.gz" "$NAME"
echo "==> $ROOT/dist/$NAME-linux-x86_64.tar.gz ($(du -h "$ROOT/dist/$NAME-linux-x86_64.tar.gz" | cut -f1)," \
     "$(ls "$OUT/lib" | wc -l) bundled libraries, needs $GLIBC or newer)"
