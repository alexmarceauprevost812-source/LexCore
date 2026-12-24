#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - le resume du materiel au demarrage : deux PC tres differents, en mode vraie-machine.
#   complet : deux disques SATA, un CD, un NVMe, un reseau, de l'USB, clavier et souris PS/2 ;
#   nu      : ni disque ni controleur PS/2 (ni clavier, ni souris).
# Chaque ligne attendue doit y etre, et aucun disque ne doit changer (sha256).
# Usage : outils/test-materiel.sh <noyau> <image du disque en memoire> <dossier de travail>
NOYAU=$1; IMAGE=$2
T=$(mktemp -d -p "$3"); trap 'rm -rf "$T"' EXIT
echo "==> Le materiel trouve au demarrage (build/test-materiel-*.txt)"
for d in un deux nvme; do dd if=/dev/urandom of="$T/$d.img" bs=1M count=20 status=none; done
truncate -s 1M "$T/cd.iso"
(cd "$T" && sha256sum un.img deux.img nvme.img > avant)
rouler() {   # nom, options de QEMU
    n=$1; shift; : > "$T/$n.txt"
    qemu-system-x86_64 -kernel "$NOYAU" -initrd "$IMAGE" -append "vraie-machine micrologiciel=pc" -display none -serial stdio -no-reboot "$@" \
        < /dev/null > "$T/$n.txt" 2>&1 & q=$!
    i=0; while [ $i -lt 180 ] && kill -0 $q 2> /dev/null && ! grep -aq "LexCore est pret" "$T/$n.txt"; do sleep 1; i=$((i + 1)); done
    kill $q 2> /dev/null; wait $q 2> /dev/null
    tr -d '\r' < "$T/$n.txt" > build/test-materiel-$n.txt
}
rouler complet -m 1024 -device ahci,id=s -drive file="$T/un.img",format=raw,if=none,id=a -device ide-hd,drive=a,bus=s.0 \
    -drive file="$T/deux.img",format=raw,if=none,id=b -device ide-hd,drive=b,bus=s.1 \
    -drive file="$T/cd.iso",format=raw,if=none,id=c,media=cdrom,readonly=on -device ide-cd,drive=c,bus=s.2 \
    -drive file="$T/nvme.img",format=raw,if=none,id=d -device nvme,drive=d,serial=1 -device e1000 -device qemu-xhci &
rouler nu -machine q35,i8042=off -m 512 -nic none &
wait
echecs=0
voir() { if grep -aqE "$2" build/test-materiel-$1.txt; then echo "  [ok] $1 : $(grep -aoE "$2" build/test-materiel-$1.txt | head -1 | tr -s ' ')"
         else echo "  [ECHEC] $1 : pas de ligne \"$2\""; echecs=$((echecs + 1)); fi; }
voir complet "Démarrage  : BIOS"
voir complet "Processeur : [A-Za-z].*"
voir complet "Mémoire    : 102[0-9] Mo dans le PC, dont [0-9]+ Mo"
voir complet "Carte      : QEMU \(1234:1111\), sans pilote.*"
voir complet "Disque     : QEMU HARDDISK, 20 Mo, VERROUILLÉ \(lecture seule\)"
voir complet "et 1 autre\(s\) sur les prises SATA.*"
voir complet "et 1 lecteur\(s\) de CD"
voir complet "NVMe : .*pas touché"
voir complet "Clavier    : il répond.*"
voir complet "Souris     : elle répond, avec roulette"
voir complet "USB        : 1 contrôleur.*"
voir complet "Réseau     : Intel \(8086:100e\).*"
voir nu "Mémoire    : 51[0-9] Mo dans le PC.*"
voir nu "Disque     : aucun que LexCore sache lire"
voir nu "Clavier    : AUCUN.*"
voir nu "Souris     : AUCUNE"
if (cd "$T" && sha256sum -c avant > /dev/null 2>&1); then echo "  [ok] les trois disques sont identiques, octet pour octet (sha256)"
else echo "  [ECHEC] un disque a change"; echecs=$((echecs + 1)); fi
[ $echecs = 0 ] || { echo "ECHEC : le materiel ($echecs)"; exit 1; }
echo "==> Le materiel : tout est juste"
