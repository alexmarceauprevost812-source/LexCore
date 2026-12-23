#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - la securite des vrais PC (make test-verrou) : dans le mode "vraie-machine", la
# racine est en memoire et RIEN n'est ecrit sur le disque du PC. Trois machines a la fois :
#   1. AHCI, et le disque du PC est le pire cas : un disque de LexCore, avec son etiquette ;
#   2. ATA PIO, le meme disque ;
#   3. sans le mode, un disque qui n'est PAS a LexCore (sans etiquette) : le noyau, demarre
#      comme d'habitude avec tous ses essais, ne doit rien y ecrire non plus.
# Le noyau essaie pour de vrai d'ecrire (1 et 2). Preuve : le sha256 de tout le disque, avant
# et apres. Les images sont courtes (64 Mo), sans -snapshot.
# Usage : outils/test-verrou.sh <noyau> <image du disque en memoire> <dossier de travail>
set -u
NOYAU=$1; IMAGE=$2
T=$(mktemp -d -p "$3")
trap 'rm -rf "$T"' EXIT
echo "==> La securite des vrais PC : le disque du PC reste identique, octet pour octet (build/test-verrou-*.txt)"
mkdir -p "$T/pc/essais"; echo "un fichier du PC" > "$T/pc/bienvenue.txt"
sh "$(dirname "$0")/disque.sh" "$T/pc" "$T/ahci.img" 64
dd if=/dev/urandom of="$T/ahci.img" bs=1M seek=62 count=2 conv=notrunc status=none     # la fin du disque : pas des zeros
cp "$T/ahci.img" "$T/pio.img"; cp "$T/ahci.img" "$T/autre.img"
tune2fs -L "Windows" "$T/autre.img" > /dev/null
for n in ahci pio autre; do sha256sum "$T/$n.img" | cut -d' ' -f1 > "$T/$n.avant"; done
AHCI="-device ahci,id=ahci -device ide-hd,drive=d,bus=ahci.0"
rouler() {   # nom, options du noyau, options de QEMU
    n=$1; mots=$2; shift 2
    timeout 240 qemu-system-i386 -m 512 -kernel "$NOYAU" -append "$mots" -display none -serial stdio \
        -device isa-debug-exit,iobase=0xf4,iosize=0x04 -no-reboot "$@" < /dev/null > "build/test-verrou-$n.txt" 2>&1
}
rouler ahci "vraie-machine essais=verrou sortie=qemu" -initrd "$IMAGE" -drive file="$T/ahci.img",format=raw,if=none,id=d $AHCI &
rouler pio "vraie-machine essais=verrou sortie=qemu disque=pio" -initrd "$IMAGE" -drive file="$T/pio.img",format=raw,if=ide &
rouler autre "essais=disque sortie=qemu" -drive file="$T/autre.img",format=raw,if=none,id=d $AHCI &
wait
echecs=0
dire() { if [ "$1" = 0 ]; then echo "  [ok] $2"; else echo "  [ECHEC] $2"; echecs=$((echecs + 1)); fi; }
for n in ahci pio; do
    tr -d '\r' < build/test-verrou-$n.txt > "$T/$n.txt"
    grep -aq "Essais du verrou finis (0 en echec)" "$T/$n.txt"; dire $? "$n, vraie machine : la racine est en memoire, et le pilote refuse d'ecrire sur le disque du PC"
    grep -aq "VERROUILLE en lecture seule" "$T/$n.txt"; dire $? "$n : le disque du PC est vu, et annonce verrouille"
done
tr -d '\r' < build/test-verrou-autre.txt > "$T/autre.txt"
grep -aq "Disque (AHCI, DMA)" "$T/autre.txt"; dire $? "un disque sans l'etiquette de LexCore : il est vu"
grep -aq "ECHEC.*ecrire puis relire un secteur" "$T/autre.txt"; dire $? "un disque sans l'etiquette : l'essai d'ecriture du demarrage est refuse"
for n in ahci pio autre; do
    [ "$(sha256sum "$T/$n.img" | cut -d' ' -f1)" = "$(cat "$T/$n.avant")" ]; dire $? "$n : le disque du PC est identique, octet pour octet (sha256)"
done
if [ $echecs -ne 0 ]; then echo "ECHEC : la securite des vrais PC ($echecs)"; exit 1; fi
echo "==> La securite des vrais PC : tout est juste"
