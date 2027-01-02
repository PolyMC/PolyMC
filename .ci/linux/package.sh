#!/bin/sh -e

ROOTDIR="$PWD"
BUILDDIR="${BUILDDIR:-$ROOTDIR/build}"
ARTIFACTS_DIR="$ROOTDIR/artifacts"
INSTALL="$PWD/install"

ANYLINUX_COMMIT="78f0d741867e04f0241abf052b4802bcdff35cb5"
SHARUN="https://raw.githubusercontent.com/pkgforge-dev/Anylinux-AppImages/${ANYLINUX_COMMIT}/useful-tools/quick-sharun.sh"
SHARUN_SHA256="df955ea266e8a040d59683b3d0fe5efccb25065281e2deb45743b9ddcdfe3a06"

cmake --install "$BUILDDIR" --prefix "${INSTALL}/usr"

# variables to be used on quick-sharun and uruntime2appimage
export ICON="$ROOTDIR/program_info/org.polymc.PolyMC.svg"
export DESKTOP="$BUILDDIR/program_info/org.polymc.PolyMC.desktop"
export OPTIMIZE_LAUNCH=1
export USE_HOST_DRIVERS=1

ADD_HOOKS=""
if [ "${DEVEL:-true}" != "true" ]; then
	ADD_HOOKS="self-updater.hook"
fi

export ADD_HOOKS
export OUTPATH="$ARTIFACTS_DIR"
export OUTNAME="PolyMC-Linux-$ARCH-$VERSION.AppImage"
UPINFO="gh-releases-zsync|PolyMC|PolyMC|latest|PolyMC-Linux-${ARCH}-*.AppImage.zsync"

export UPINFO

# deploy
curl -fsSL --retry 30 "$SHARUN" -o quick-sharun
printf '%s  %s\n' "$SHARUN_SHA256" "quick-sharun" | sha256sum -c -
chmod a+x quick-sharun
./quick-sharun "${INSTALL}/usr/bin/polymc-qt" "${INSTALL}/usr/bin/polymc" "${INSTALL}/usr/share/"

# MAKE APPIMAGE WITH URUNTIME
echo "-- Generating AppImage..."
./quick-sharun --make-appimage

echo "Linux package created: $OUTPATH/$OUTNAME"