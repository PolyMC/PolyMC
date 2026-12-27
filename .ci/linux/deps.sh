#!/bin/sh -eux

# SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
# SPDX-License-Identifier: GPL-3.0-or-later

ANYLINUX_COMMIT="78f0d741867e04f0241abf052b4802bcdff35cb5"
EXTRA_PACKAGES="https://raw.githubusercontent.com/pkgforge-dev/Anylinux-AppImages/${ANYLINUX_COMMIT}/useful-tools/get-debloated-pkgs.sh"
EXTRA_PACKAGES_SHA256="ed6040110f3c5793be0cb577dc60f2922c90a32ba7e108e37cc1aa0e49fed43b"

echo "Installing build dependencies..."
echo "---------------------------------------------------------------"
pacman -Syu --noconfirm --overwrite "*" \
	base-devel \
	cmake \
	curl \
	git \
	jdk8-openjdk \
	ninja \
	patchelf \
	qt6-tools \
	libarchive \
	qt6-imageformats \
	qt6-svg \
	qt6-wayland \
	scdoc \
	strace \
	unzip \
	xorg-server-xvfb \
	wget \
	zsync

if [ "$(uname -m)" = 'x86_64' ]; then
	pacman -Syu --noconfirm --overwrite "*" haskell-gnutls svt-av1
fi

echo "Installing debloated packages..."
echo "---------------------------------------------------------------"
wget --retry-connrefused --tries=30 -O get-debloated-pkgs.sh "$EXTRA_PACKAGES"
printf '%s  %s\n' "$EXTRA_PACKAGES_SHA256" "get-debloated-pkgs.sh" | sha256sum -c -
chmod +x get-debloated-pkgs.sh
./get-debloated-pkgs.sh qt6-base-mini libxml2-mini icu-mini

echo "All done!"
echo "---------------------------------------------------------------"
