#!/bin/sh
# Packs a built program into an AppImage: linux/appimage.sh PROGRAM OUT_FILE
# APPIMAGETOOL and APPIMAGE_RUNTIME name the packing tool and the starter it puts in front.
set -eu
cd "$(dirname "$0")/.."
program=$(realpath "$1") out=$(realpath -m "$2") dir=build/AppDir
rm -rf $dir && mkdir -p $dir/usr/bin $dir/usr/lib $dir/usr/share/licenses
cp "$program" $dir/usr/bin/bloodymirror
# Every desktop has the rest: PipeWire, GLib, X11, Wayland and the font libraries have to match it.
for l in libwgpu_native.so libturbojpeg.so.0 libXtst.so.6; do
    cp -L "$(ldd "$program" | awk -v l="$l" 'index($1, l) { print $3; exit }')" $dir/usr/lib/$l
done
patchelf --set-rpath '$ORIGIN/../lib' $dir/usr/bin/bloodymirror
for n in $(patchelf --print-needed $dir/usr/bin/bloodymirror); do case $n in */*) patchelf --replace-needed "$n" "$(basename "$n")" $dir/usr/bin/bloodymirror ;; esac; done
echo "taken from the desktop: $(patchelf --print-needed $dir/usr/bin/bloodymirror | tr '\n' ' ')"
cp /usr/share/doc/libturbojpeg/copyright $dir/usr/share/licenses/libturbojpeg.txt
cp /usr/share/doc/libxtst6/copyright $dir/usr/share/licenses/libXtst.txt
[ -z "${WGPU_LICENSES:-}" ] || cp "$WGPU_LICENSES"/*LICENSE* $dir/usr/share/licenses/
cp LICENSE THIRD-PARTY-NOTICES.md $dir/usr/share/licenses/
cp art/icon.png $dir/bloodymirror.png
cat > $dir/bloodymirror.desktop <<D
[Desktop Entry]
Type=Application
Name=BloodyMirror
Comment=Lets your main PC see and control this one.
Exec=bloodymirror
Icon=bloodymirror
Categories=Network;RemoteAccess;
Terminal=false
D
ln -s usr/bin/bloodymirror $dir/AppRun
ARCH=x86_64 "$APPIMAGETOOL" --appimage-extract-and-run --no-appstream --runtime-file "$APPIMAGE_RUNTIME" $dir "$out"
