#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - endurance avec Wine (make test-endurance-wine).
# Usage : outils/endurance-wine.sh <noyau> <racine du disque> <dossier de Wine prepare> <minutes> <journal>
# Un disque neuf, fait comme pour test-wine : la racine du jour plus le dossier de
# Wine deja prepare (wineboot). LexCore y tourne <minutes> minutes, option
# endurance_wine=5 : le 1er tour puis un sur cinq lancent bonjour.exe et cmd.exe par
# Wine, pendant les trois /bin/endurance. Puis e2fsck verifie ce disque.
set -u
NOYAU=$1
RACINE=$2
PREFIXE=$3
MINUTES=$4
JOURNAL=$5
if [ ! -f "$PREFIXE/.pret-wine" ]; then
    echo "ECHEC : le dossier de Wine n'est pas prepare ($PREFIXE) : make test-wine le prepare"; exit 1
fi
TRAVAIL=$(mktemp -d -p "$(dirname "$RACINE")")    # pas dans /tmp : il est souvent trop petit
trap 'rm -rf "$TRAVAIL"' EXIT
cp -a "$RACINE" "$TRAVAIL/racine"
rm -rf "$TRAVAIL/racine/home/wine/.wine" && cp -a "$PREFIXE/.wine" "$TRAVAIL/racine/home/wine/.wine"
sh "$(dirname "$0")/disque.sh" "$TRAVAIL/racine" "$TRAVAIL/essai.img"
rm -rf "$TRAVAIL/racine"

echo "==> Endurance avec Wine : $MINUTES minute(s) ($JOURNAL)"
timeout $((MINUTES * 60 + 1200)) qemu-system-i386 -m 256 -kernel "$NOYAU" \
    -drive file="$TRAVAIL/essai.img",format=raw,if=none,id=disque -device ahci,id=ahci -device ide-hd,drive=disque,bus=ahci.0 \
    -append "endurance=$MINUTES endurance_wine=5 sortie=qemu" -device isa-debug-exit,iobase=0xf4,iosize=1 \
    -display none -serial stdio < /dev/null 2>&1 | tr -d '\r' | tee "$JOURNAL" | grep -aE "^Tour|Endurance|ECHEC|code|tache"
if ! grep -aq "Essais d'endurance finis (0 en echec)" "$JOURNAL"; then
    echo "ECHEC : l'endurance avec Wine n'a pas fini juste"; exit 1
fi
if e2fsck -fn "$TRAVAIL/essai.img" > "$TRAVAIL/fsck.txt" 2>&1; then
    echo "  [ok] e2fsck : le disque est propre apres l'endurance avec Wine"
else
    echo "ECHEC : e2fsck :"; tail -5 "$TRAVAIL/fsck.txt"; exit 1
fi
