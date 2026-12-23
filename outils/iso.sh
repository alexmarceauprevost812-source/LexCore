#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - un CD qui demarre LexCore par GRUB, comme sur un vrai PC.
# Usage : [MEMOIRE=<image ext2>] outils/iso.sh <noyau> <sortie.iso> [options du noyau...]
# MEMOIRE : la cle USB. GRUB charge aussi cette image en memoire (la racine), le menu
# attend 10 secondes, et l'ISO doit demarrer par BIOS et par UEFI. Le mode texte VGA
# n'existe pas en UEFI : la, le menu n'offre pas cette entree.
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
module=""; attente=0
if [ -n "${MEMOIRE:-}" ]; then
    for p in i386-pc x86_64-efi; do
        [ -d /usr/lib/grub/$p ] || { echo "ECHEC : il manque GRUB pour $p (paquets grub-pc-bin et grub-efi-amd64-bin)"; exit 1; }
    done
    cp "$MEMOIRE" "$dossier/boot/memoire.img"
    module="module /boot/memoire.img"; attente=10
    options="$options micrologiciel=\$grub_platform"
    titre="LexOS, essayer sans installer"
fi
case " $options " in *" ecran=texte "*) defaut=1 ;; *) defaut=0 ;; esac
cat > "$dossier/boot/grub/grub.cfg" <<FIN
set timeout=$attente
set default=$defaut
insmod all_video
menuentry "${titre:-LexOS}" {
    multiboot /boot/lexcore.bin $options
    $module
    boot
}
if [ "\$grub_platform" = "pc" ]; then
menuentry "LexOS, mode texte" {
    multiboot /boot/lexcore-texte.bin $options
    $module
    boot
}
fi
FIN
if ! grub-mkrescue -o "$sortie" "$dossier" > "$journal" 2>&1; then
    cat "$journal"
    echo "ECHEC : grub-mkrescue (paquets grub-pc-bin, xorriso et mtools)"
    exit 1
fi
