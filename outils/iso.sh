#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - un CD qui demarre LexCore par GRUB, comme sur un vrai PC.
# Usage : outils/iso.sh <noyau> <sortie.iso> [options du noyau...]
# GRUB lit l'en-tete Multiboot du noyau, prepare l'ecran graphique demande
# (1024 x 768 x 32, par VBE ; par GOP sur un PC UEFI) et le donne au noyau.
#
# Le menu a deux entrees :
#   "LexOS"              : l'ecran graphique ;
#   "LexOS, mode texte"  : une copie du noyau dont l'en-tete ne demande PAS
#                          d'ecran graphique (seuls le drapeau 2 et la somme de
#                          controle changent). Quand l'en-tete le demande, GRUB
#                          allume toujours le graphique (gfxpayload=text n'y fait
#                          rien), et le mode texte VGA ne revient plus : ce serait
#                          un ecran noir. Avec ecran=texte dans les options, c'est
#                          cette entree qui part.
set -e
noyau=$1
sortie=$2
shift 2
dossier=$(mktemp -d)
journal=$(mktemp)
trap 'rm -rf "$dossier" "$journal"' EXIT
mkdir -p "$dossier/boot/grub"
cp "$noyau" "$dossier/boot/lexcore.bin"
python3 - "$noyau" "$dossier/boot/lexcore-texte.bin" <<'FIN'
import struct, sys
d = bytearray(open(sys.argv[1], "rb").read())
for i in range(0, 8192 - 12, 4):                      # l'en-tete est dans les 8 premiers Ko
    magie, drapeaux, somme = struct.unpack_from("<III", d, i)
    if magie == 0x1BADB002 and (magie + drapeaux + somme) & 0xFFFFFFFF == 0:
        drapeaux &= ~4                                 # plus de demande d'ecran graphique
        struct.pack_into("<II", d, i + 4, drapeaux, (-(magie + drapeaux)) & 0xFFFFFFFF)
        open(sys.argv[2], "wb").write(d)
        break
else:
    sys.exit("en-tete Multiboot introuvable")
FIN
options="$*"
case " $options " in *" ecran=texte "*) defaut=1 ;; *) defaut=0 ;; esac
cat > "$dossier/boot/grub/grub.cfg" <<FIN
set timeout=0
set default=$defaut
insmod all_video
menuentry "LexOS" {
    multiboot /boot/lexcore.bin $options
    boot
}
menuentry "LexOS, mode texte" {
    multiboot /boot/lexcore-texte.bin $options
    boot
}
FIN
if ! grub-mkrescue -o "$sortie" "$dossier" > "$journal" 2>&1; then
    cat "$journal"
    echo "ECHEC : grub-mkrescue (paquets grub-pc-bin, xorriso et mtools)"
    exit 1
fi
