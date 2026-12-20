#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - jamais d'ecran noir : deux demarrages complets en mode texte VGA, en
# meme temps, tous les essais du demarrage compris :
#   - sans ecran graphique (QEMU -kernel ne donne pas de framebuffer) ;
#   - par GRUB, avec l'ecran graphique, mais l'option ecran=texte.
# Les disques sont en -snapshot : rien n'est ecrit sur le vrai.
# Usage : outils/test-texte.sh <noyau> <disque>
NOYAU=$1
DISQUE=$2
DISQUE_AHCI="-drive file=$DISQUE,format=raw,if=none,id=disque,snapshot=on -device ahci,id=ahci -device ide-hd,drive=disque,bus=ahci.0"
echo "==> Mode texte : sans ecran graphique, et avec ecran=texte (deux demarrages)"
sh outils/iso.sh "$NOYAU" build/texte.iso ecran=texte || exit 1
: > build/test-texte-kernel.txt
: > build/test-texte-grub.txt
# shellcheck disable=SC2086
qemu-system-i386 -m 256 -kernel "$NOYAU" $DISQUE_AHCI -display none -serial stdio < /dev/null > build/test-texte-kernel.txt 2>&1 &
A=$!
# shellcheck disable=SC2086
qemu-system-i386 -m 256 -cdrom build/texte.iso -boot d $DISQUE_AHCI -display none -serial stdio < /dev/null > build/test-texte-grub.txt 2>&1 &
B=$!
trap 'kill $A $B 2>/dev/null' EXIT
t=0
until grep -aq "LexCore est pret" build/test-texte-kernel.txt && grep -aq "LexCore est pret" build/test-texte-grub.txt; do
    sleep 2; t=$((t + 2))
    if [ $t -ge 900 ] || grep -aq "PANIQUE" build/test-texte-kernel.txt build/test-texte-grub.txt; then break; fi
done
kill $A $B 2>/dev/null
echecs=0
verifier() {   # $1 fichier, $2 ligne attendue du mode texte, $3 nom
    tr -d '\r' < "$1" > "$1.net"
    if ! grep -aq "LexCore est pret" "$1.net"; then echo "  [ECHEC] $3 : LexCore n'a pas fini de demarrer"; echecs=$((echecs + 1)); return; fi
    if grep -aE "\[ECHEC\]|PANIQUE|essai\(s\) en echec" "$1.net"; then echo "  [ECHEC] $3 : voir ci-dessus"; echecs=$((echecs + 1)); return; fi
    if ! grep -aqF "$2" "$1.net"; then echo "  [ECHEC] $3 : pas de \"$2\""; echecs=$((echecs + 1)); return; fi
    if grep -aq "Ecran graphique" "$1.net"; then echo "  [ECHEC] $3 : l'ecran est passe en graphique"; echecs=$((echecs + 1)); return; fi
    echo "  [ok] $3 : mode texte, $(grep -acF '[ OK ]' "$1.net") essais [ OK ], aucun en echec"
}
verifier build/test-texte-kernel.txt "Ecran : mode texte VGA (le chargeur n'a pas donne d'ecran graphique)" "sans ecran graphique (QEMU -kernel)"
verifier build/test-texte-grub.txt "Ecran : mode texte VGA (option ecran=texte)" "GRUB avec ecran=texte"
[ $echecs -eq 0 ] || { echo "ECHEC : mode texte"; exit 1; }
