#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Construit le Wine minimal de LexCore : Wine 10.0, 32 bits (i386), sans X11, son ni graphique.
# Sources officielles de WineHQ, signature GPG et SHA-256 verifies avant usage.
# Resultat : ~/wine-lexcore/installe/opt/wine (le Makefile de LexCore le copie sur le disque).
# Outils : gcc (avec -m32), flex, bison, pkg-config, gcc-mingw-w64-i686, gpg.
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
mkdir -p build32 && cd build32
[ -f Makefile ] || ../wine-$VERSION/configure --prefix=/opt/wine --disable-tests \
  --without-x --without-wayland --without-freetype --without-fontconfig --without-opengl --without-vulkan \
  --without-alsa --without-pulse --without-oss --without-coreaudio --without-gstreamer --without-ffmpeg \
  --without-cups --without-dbus --without-sane --without-gphoto --without-usb --without-v4l2 --without-udev \
  --without-gnutls --without-krb5 --without-gssapi --without-netapi --without-pcap --without-pcsclite \
  --without-sdl --without-capi --without-opencl --without-unwind --without-inotify --without-xcomposite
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
