#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
# The part of tools/package-linux.sh that runs inside the container.
set -e
cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux -j "$(nproc)" --target vxpinball

root=/tmp/root
lib=$root/usr/lib/vxpinball
doc=$root/usr/share/doc/vxpinball
mkdir -p "$lib" "$doc/licenses" "$root/usr/bin" "$root/usr/share/applications" \
    "$root/usr/share/icons/hicolor/scalable/apps"
install -m 755 tools/linux/vxpinball "$root/usr/bin/vxpinball"
install -m 755 build-linux/vxpinball "$lib/vxpinball"
install -m 644 build-linux/pinmame/build/libpinmame.so.3.* "$lib/"
strip "$lib"/*
# PinMAME beside the program; bundled libraries, in an AppImage, one up.
patchelf --set-rpath '$ORIGIN:$ORIGIN/..' "$lib/vxpinball"
install -m 644 tools/linux/vxpinball.desktop "$root/usr/share/applications/"
install -m 644 tools/linux/vxpinball.svg "$root/usr/share/icons/hicolor/scalable/apps/"
cp LICENSE "$doc/copyright"
cp LICENSE.exception "$doc/"
cp build-linux/pinmame/src/LICENSE "$doc/licenses/PinMAME.txt"
cp /usr/share/common-licenses/LGPL-2.1 "$doc/licenses/LGPL-2.1.txt"
[ ! -f build-linux/VXPinball-manual.pdf ] || cp build-linux/VXPinball-manual.pdf "$doc/"
sed -n "/^## Third party/,\$p" tools/linux/THIRD-PARTY.md > "$doc/THIRD-PARTY.md"

# The Debian package.
pkg=/tmp/deb
rm -rf "$pkg"
cp -a "$root" "$pkg"
mkdir "$pkg/DEBIAN"
cat > "$pkg/DEBIAN/control" <<CONTROL
Package: vxpinball
Version: $VERSION
Architecture: amd64
Section: games
Priority: optional
Maintainer: VXPinball <https://github.com/protoman/VisualPinball2D>
Homepage: https://github.com/protoman/VisualPinball2D
Installed-Size: $(du -sk "$root" | cut -f1)
Depends: libc6 (>= 2.36), libstdc++6 (>= 12), libgcc-s1, zlib1g, libsdl2-2.0-0 (>= 2.0.18), libsdl2-image-2.0-0 (>= 2.6), libsdl2-mixer-2.0-0
Recommends: git
Description: 2D pinball player for Visual Pinball .vpx tables
 Plays .vpx tables in 2D, running their scripts, and can run the ROMs of real
 machines through PinMAME. No tables or ROMs are included.
CONTROL
dpkg-deb --root-owner-group --build "$pkg" "dist/vxpinball_${VERSION}_amd64.deb"

# The AppImage: the same files, with the libraries it needs.
app=/tmp/VXPinball.AppDir
rm -rf "$app"
cp -a "$root" "$app"
cp /opt/sdl/licenses/*.txt "$app/usr/share/doc/vxpinball/licenses/"
printf '#!/bin/sh\nexec "$(dirname "$(readlink -f "$0")")/usr/bin/vxpinball" "$@"\n' > /tmp/AppRun
chmod 755 /tmp/AppRun
curl -fsSL -o /tmp/linuxdeploy https://github.com/linuxdeploy/linuxdeploy/releases/download/1-alpha-20250213-2/linuxdeploy-x86_64.AppImage
chmod 755 /tmp/linuxdeploy
cd /tmp
# Its own SDL_image and SDL_mixer, not the system's: see the Dockerfile.
LD_LIBRARY_PATH=/opt/sdl/lib APPIMAGE_EXTRACT_AND_RUN=1 ARCH=x86_64 LINUXDEPLOY_OUTPUT_VERSION="$VERSION" NO_STRIP=1 ./linuxdeploy \
    --appdir "$app" --deploy-deps-only "$app/usr/lib/vxpinball" --custom-apprun /tmp/AppRun \
    --desktop-file "$app/usr/share/applications/vxpinball.desktop" \
    --icon-file "$app/usr/share/icons/hicolor/scalable/apps/vxpinball.svg" --output appimage
mv /tmp/VXPinball*.AppImage "/src/dist/VXPinball-${VERSION}-x86_64.AppImage"
