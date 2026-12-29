#!/bin/sh -eux
# Packages the headless launch tests need in the Arch container: Xvfb and
# software GL. The AppImage brings its own Qt.
# Set E2E_JAVA=<major> to also install a system JDK.

pacman -Syu --noconfirm --needed \
	mesa xorg-server-xvfb xorg-xrandr zstd
if [ -n "${E2E_JAVA:-}" ]; then
	pacman -S --noconfirm --needed "jdk${E2E_JAVA}-openjdk"
fi
