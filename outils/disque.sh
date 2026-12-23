#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - construit le disque ext2 a partir d'un dossier racine, avec les vrais
# proprietaires : root (0) pour tout le systeme, l'utilisateur wine (1000) pour
# /home/wine. mke2fs -d recopie le proprietaire des fichiers d'origine (votre
# utilisateur sous WSL) : fakeroot lui fait croire a ceux qu'on veut, sans sudo.
# L'etiquette LEXCORE dit au noyau que ce disque est a lui : sans elle, il refuse d'y ecrire.
# Usage : outils/disque.sh <racine> <image> [taille en Mo, 2048 sinon]
set -e
RACINE=$1
IMAGE=$2
MO=${3:-2048}
BLOCS=$(( (MO - 2) * 1024 ))            # les 2 derniers Mo restent hors d'ext2 (essai d'ecriture brute)
dd if=/dev/zero of="$IMAGE" bs=1M count=0 seek="$MO" status=none
if command -v fakeroot > /dev/null; then
    fakeroot sh -c "chown -R 0:0 '$RACINE' && { [ ! -d '$RACINE/home/wine' ] || chown -R 1000:1000 '$RACINE/home/wine'; } &&
                    mke2fs -q -F -L LEXCORE -t ext2 -b 1024 -d '$RACINE' '$IMAGE' $BLOCS"
else
    echo "==> ATTENTION : fakeroot absent, les fichiers du disque appartiendront a l'uid $(id -u)"
    mke2fs -q -F -L LEXCORE -t ext2 -b 1024 -d "$RACINE" "$IMAGE" $BLOCS
fi
