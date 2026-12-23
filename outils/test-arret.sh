#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - eteindre et redemarrer la machine (sur une copie du disque ; -snapshot pour la 2e).
#   1. le programme "arret redemarrer" : LexCore repart, et QEMU (-no-reboot) s'arrete
#      a la remise a zero au lieu de redemarrer. Un programme ecrivait sur le disque
#      a ce moment-la : e2fsck doit le trouver sain ;
#   2. la commande "eteindre" du shell : l'ACPI coupe le courant, QEMU s'arrete seul.
# Les deux machines tournent en meme temps. Sans arret, QEMU serait tue par timeout (124).
# Usage : outils/test-arret.sh <noyau> <disque> <dossier de travail>
NOYAU=$1
DISQUE=$2
ICI=$(dirname "$0")
echo "==> Eteindre et redemarrer la machine (build/test-arret-*.txt)"
COPIE=$(mktemp -p "$3" test-arret-XXXXXX.img)
trap 'rm -f "$COPIE"' EXIT
cp --sparse=always "$DISQUE" "$COPIE"
machine() {   # $1 nom, $2 disque, puis les options de QEMU ; les commandes arrivent sur l'entree
    nom=$1; image=$2; shift 2
    timeout 600 qemu-system-i386 -m 256 -kernel "$NOYAU" -display none -serial stdio \
        -drive file="$image",format=raw,if=none,id=disque -device ahci,id=ahci -device ide-hd,drive=disque,bus=ahci.0 \
        "$@" > "build/test-arret-$nom.txt" 2>&1
    echo $? > "build/test-arret-$nom.code"
}
rm -f build/test-arret-*.txt build/test-arret-*.code
# un programme qui dort et un autre qui refuse SIGTERM : arret doit les finir quand meme
SORTIE=build/test-arret-redemarrer.txt sh "$ICI/clavier-serie.sh" 400 "sh -i" "sleep 1000 &" \
    "(trap '' TERM; while :; do cp /bin/busybox /tmp/ecrit; rm /tmp/ecrit; done) &" "/bin/arret redemarrer" PAUSE=30 | machine redemarrer "$COPIE" -no-reboot &
SORTIE=build/test-arret-eteindre.txt sh "$ICI/clavier-serie.sh" 400 "eteindre" PAUSE=10 | machine eteindre "$DISQUE" -snapshot &
wait
echecs=0
verifier() {   # $1 nom, $2 ce que LexCore ecrit, $3 quoi
    if [ "$(cat "build/test-arret-$1.code")" = 0 ] && tr -d '\r' < "build/test-arret-$1.txt" | grep -aq "^$2" &&
       ! grep -aq "Tu peux couper le courant" "build/test-arret-$1.txt"; then
        echo "  [ok] $3"
    else
        echo "  [ECHEC] $3 (QEMU : code $(cat "build/test-arret-$1.code"))"; echecs=$((echecs + 1))
    fi
}
verifier redemarrer "LexCore redemarre" "\"arret redemarrer\" : les programmes finissent, la machine repart"
verifier eteindre "LexCore s'eteint" "\"eteindre\" dans le shell : le courant est coupe (ACPI)"
if e2fsck -fn "$COPIE" > build/test-arret-e2fsck.txt 2>&1; then
    echo "  [ok] e2fsck : le disque est sain, meme arrete en pleine ecriture"
else
    echo "  [ECHEC] e2fsck apres l'arret :"; head -8 build/test-arret-e2fsck.txt; echecs=$((echecs + 1))
fi
if [ $echecs -ne 0 ]; then echo "ECHEC : l'arret de la machine ($echecs)"; exit 1; fi
