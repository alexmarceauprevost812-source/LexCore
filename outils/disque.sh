#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - construit le disque ext2 a partir d'un dossier racine, avec les vrais
# proprietaires : root (0) pour tout le systeme, l'utilisateur wine (1000) pour
# /home/wine. mke2fs -d recopie le proprietaire des fichiers d'origine (votre
# utilisateur sous WSL) : fakeroot lui fait croire a ceux qu'on veut, sans sudo.
# Usage : outils/disque.sh <racine> <image>
set -e
RACINE=$1
IMAGE=$2
dd if=/dev/zero of="$IMAGE" bs=1M count=0 seek=2048 status=none
if command -v fakeroot > /dev/null; then
    fakeroot sh -c "chown -R 0:0 '$RACINE' && { [ ! -d '$RACINE/home/wine' ] || chown -R 1000:1000 '$RACINE/home/wine'; } &&
                    mke2fs -q -F -t ext2 -b 1024 -d '$RACINE' '$IMAGE' 2095104"
else
    echo "==> ATTENTION : fakeroot absent, les fichiers du disque appartiendront a l'uid $(id -u)"
    mke2fs -q -F -t ext2 -b 1024 -d "$RACINE" "$IMAGE" 2095104
fi
