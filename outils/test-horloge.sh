#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - le temps, sur chaque compteur (TSC, HPET, aucun), en emulation et sous KVM.
# Chaque machine demarre jusqu'a l'essai de l'horloge : 2 secondes, comparees a l'horloge CMOS.
# KVM compte : il redonne d'un coup les interruptions manquees. Sans /dev/kvm (CI), ses
# machines sont sautees, et l'essai le dit.
# Usage : outils/test-horloge.sh <noyau>
NOYAU=$1
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p build
un() {   # nom, compteur attendu, options du noyau, options de QEMU
    n=$1; attendu=$2; mots=$3; shift 3
    qemu-system-i386 -m 256 -kernel "$NOYAU" -append "ecran=texte $mots" -display none -serial stdio "$@" \
        < /dev/null > "$T/$n.txt" 2>&1 & q=$!
    i=0; while [ $i -lt 120 ] && kill -0 $q 2> /dev/null && ! grep -aq "tics comptes.*compteur" "$T/$n.txt"; do sleep 0.5; i=$((i + 1)); done
    kill $q 2> /dev/null; wait $q 2> /dev/null
    vu=$(tr -d '\r' < "$T/$n.txt" | grep -a "tics comptes")
    if grep -aq "\[ OK \] Horloge : 2 s" "$T/$n.txt" && echo "$vu" | grep -q "compteur $attendu\$"; then
        echo "  [ok] $n :$(echo "$vu" | tr -s ' ')"
    else echo "  [ECHEC] $n (attendu : $attendu) : $vu"; tail -3 "$T/$n.txt"; fi > "$T/$n.dit"
}
echo "==> L'horloge : 2 secondes, sur chaque compteur (temoin : l'horloge CMOS)"
un tcg          HPET "" &
un tcg-tsc      TSC  compteur=tsc &
un tcg-sans-hpet PIT "" -machine hpet=off &
if [ -w /dev/kvm ]; then
    un kvm          HPET "" -accel kvm &
    un kvm-tsc      TSC  compteur=tsc -accel kvm &
    un kvm-invariant TSC "" -accel kvm -cpu host,+invtsc &
else echo "  [saute] KVM n'est pas permis ici : trois machines de moins"; fi
wait
cat "$T"/*.dit | tee build/test-horloge.txt
! grep -q ECHEC build/test-horloge.txt || { echo "ECHEC : l'horloge"; exit 1; }
echo "==> L'horloge : tout est juste"
