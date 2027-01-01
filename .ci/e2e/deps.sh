#!/bin/sh -eux
# Packages the headless launch tests need in the Arch container: Xvfb and
# software GL. The AppImage brings its own Qt.
# Set E2E_JAVA=<major> to also install a system JDK.

# libxcursor for LWJGL 2, libxi and libxtst for Java 8's AWT (Minecraft 1.12 and older)
pacman -Syu --noconfirm --needed \
	mesa procps-ng xorg-server-xvfb xorg-xrandr zstd \
	libxcursor libxi libxtst
if [ -n "${E2E_JAVA:-}" ]; then
	pacman -S --noconfirm --needed "jdk${E2E_JAVA}-openjdk"
fi
