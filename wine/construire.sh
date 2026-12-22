#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Construit le Wine minimal de LexCore : Wine 10.0, 32 bits (i386), avec X11 (winex11.drv,
# pour le serveur X de LexCore) et FreeType, mais sans son ni OpenGL. FreeType est le seul moteur
# de polices de Wine 10, meme pour ses propres polices bitmap (.fon) : sans lui, les mesures du
# texte (GetTextMetrics) ne sont pas remplies et les fenetres prennent des tailles folles.
# Sources officielles de WineHQ, signature GPG et SHA-256 verifies avant usage.
# Resultat : ~/wine-lexcore/installe/opt/wine (le Makefile de LexCore le copie sur le disque).
# Outils : gcc (avec -m32), flex, bison, pkg-config, gcc-mingw-w64-i686, gpg,
# et les en-tetes 32 bits : libx11-dev:i386 libxext-dev:i386 libfreetype-dev:i386
# (dpkg --add-architecture i386).
set -e
VERSION=10.0
SHA256=c5e0b3f5f7efafb30e9cd4d9c624b85c583171d33549d933cd3402f341ac3601
CLE=DA23579A74D4AD9AF9D3F945CEFAC8EAAF17519D       # Alexandre Julliard, WineHQ
ICI=~/wine-lexcore
mkdir -p $ICI/sources && cd $ICI/sources
for f in wine-$VERSION.tar.xz wine-$VERSION.tar.xz.sign; do
  [ -f $f ] || curl -sSfLO https://dl.winehq.org/wine/source/${VERSION%%.*}.0/$f
done
echo "$SHA256  wine-$VERSION.tar.xz" | sha256sum -c --quiet
export GNUPGHOME=$ICI/gnupg; mkdir -p $GNUPGHOME; chmod 700 $GNUPGHOME
gpg --quiet --list-keys $CLE >/dev/null 2>&1 || \
  curl -sSf https://keys.openpgp.org/vks/v1/by-fingerprint/$CLE | gpg --quiet --import
gpg --verify wine-$VERSION.tar.xz.sign wine-$VERSION.tar.xz 2>&1 | grep -q "using RSA key $CLE"

cd $ICI
[ -d wine-$VERSION ] || tar xf sources/wine-$VERSION.tar.xz
OPTIONS="--prefix=/opt/wine --disable-tests \
  --with-x --without-wayland --with-freetype --without-fontconfig --without-opengl --without-vulkan \
  --without-alsa --without-pulse --without-oss --without-coreaudio --without-gstreamer --without-ffmpeg \
  --without-cups --without-dbus --without-sane --without-gphoto --without-usb --without-v4l2 --without-udev \
  --without-gnutls --without-krb5 --without-gssapi --without-netapi --without-pcap --without-pcsclite \
  --without-sdl --without-capi --without-opencl --without-unwind --without-inotify --without-xcomposite \
  --without-xinerama --without-xrandr --without-xinput --without-xinput2 --without-xcursor --without-xfixes \
  --without-xshape --without-xshm --without-xxf86vm"
# options changees (ou premiere fois) : configurer de nouveau, dans un dossier propre
[ "$(cat build32/.options 2>/dev/null)" = "$OPTIONS" ] || rm -rf build32
mkdir -p build32 && cd build32
if [ ! -f Makefile ]; then
  # shellcheck disable=SC2086
  ../wine-$VERSION/configure $OPTIONS
  grep -q "^#define SONAME_LIBX11 " include/config.h || { echo "ECHEC : Wine sans X11 (libx11-dev:i386 ?)"; exit 1; }
  grep -q "^#define SONAME_LIBFREETYPE " include/config.h || { echo "ECHEC : Wine sans FreeType (libfreetype-dev:i386 ?)"; exit 1; }
  echo "$OPTIONS" > .options
fi
make -j"$(nproc)"
rm -rf $ICI/installe
make install DESTDIR=$ICI/installe
# Pour LexCore : sans infos de debogage ni fichiers de developpement (en-tetes, .a)
W=$ICI/installe/opt/wine
rm -rf $W/include $W/share/man
find $W/lib -name '*.a' -delete
find $W/bin $W/lib/wine/i386-unix -type f -exec sh -c 'file -b "$1" | grep -q "^ELF" && strip --strip-unneeded "$1"' _ {} \;
find $W/lib/wine/i386-windows -type f -exec i686-w64-mingw32-strip --strip-unneeded {} \; 2>/dev/null || true
du -sh $W
echo "==> Wine $VERSION installe dans $ICI/installe/opt/wine"
