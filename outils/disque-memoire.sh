#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - l'image du disque en memoire, pour la cle USB : la racine sans Wine, et sans les
# bibliotheques de 3D (Mesa et LLVM, 221 Mo a elles seules) dont le bureau ne se sert pas.
# GRUB la met en RAM (module Multiboot) : plus elle est petite, moins il faut de memoire.
# Usage : outils/disque-memoire.sh <racine> <image> [Mo libres, 64 sinon]
set -e
RACINE=$1
IMAGE=$2
LIBRES=${3:-64}
T=$(mktemp -d -p "$(dirname "$RACINE")")
trap 'rm -rf "$T"' EXIT
mkdir "$T/racine"
tar -C "$RACINE" -c --exclude=./opt/wine --exclude=./home/wine/.wine --exclude='libLLVM*' --exclude='libgallium*' --exclude='libz3*' . | tar -C "$T/racine" -x
MO=$(( $(du -sm "$T/racine" | cut -f1) + LIBRES ))
sh "$(dirname "$0")/disque.sh" "$T/racine" "$IMAGE" "$MO"
echo "==> $IMAGE : $MO Mo, dont environ $LIBRES Mo libres"
