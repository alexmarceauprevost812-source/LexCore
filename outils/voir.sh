#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexOS dans une fenetre, pour voir et essayer soi-meme (make voir) : la meme machine
# virtuelle que les essais, mais avec un ecran, la souris et le clavier.
#   - le disque est fait de la racine du jour, avec le dossier de Wine prepare par
#     test-wine (s'il existe) ; il est jete a la fin : on peut tout casser sans risque ;
#   - Xorg et le bureau partent tout seuls ;
#   - KVM quand il est permis (bien plus vite), sinon l'emulation (TCG).
# Dans la fenetre : Ctrl+Alt+G rend la souris a Windows. Fermer la fenetre arrete tout.
# Usage : outils/voir.sh <iso> <racine du disque> <dossier de Wine prepare>
# VOIR_AFFICHAGE=none et VOIR_QEMU="..." : pour l'essayer sans fenetre.
set -u
ISO=$1; RACINE=$2; PREFIXE=$3
T=$(mktemp -d -p "$(dirname "$RACINE")")
Q=0
trap 'kill $Q 2>/dev/null; rm -rf "$T"' EXIT INT TERM
echo "==> Preparation du disque (une minute environ)"
cp -a "$RACINE" "$T/racine"
if [ -f "$PREFIXE/.pret-wine" ]; then
    rm -rf "$T/racine/home/wine/.wine"; cp -a "$PREFIXE/.wine" "$T/racine/home/wine/.wine"
else
    echo "    (Wine n'est pas encore prepare : make test-wine le fait ; son premier programme sera long)"
fi
sh "$(dirname "$0")/disque.sh" "$T/racine" "$T/disque.img" && rm -rf "$T/racine"
ACCEL=tcg; [ -w /dev/kvm ] && ACCEL=kvm
: > build/voir.txt
mkfifo "$T/clavier"
# shellcheck disable=SC2086
qemu-system-i386 -accel $ACCEL -m 768 -name LexOS -cdrom "$ISO" -boot d \
    -drive file="$T/disque.img",format=raw,if=none,id=disque -device ahci,id=ahci -device ide-hd,drive=disque,bus=ahci.0 \
    -display "${VOIR_AFFICHAGE:-gtk}" -serial stdio ${VOIR_QEMU:-} < "$T/clavier" > build/voir.txt 2>&1 &
Q=$!
exec 3> "$T/clavier"
echo "==> LexOS demarre ($ACCEL) ; ses essais du demarrage passent d'abord. Journal : build/voir.txt"
attendre() { until tr -d '\r' < build/voir.txt | grep -aqE "$1"; do kill -0 $Q 2>/dev/null || { echo "ECHEC : la machine s'est arretee (build/voir.txt)"; exit 1; }; sleep 1; done; }
taper() { printf '%s\r' "$1" >&3; sleep 1; }
attendre 'LexCore est pret'
taper "sh -i"
taper "export PATH=/bin:/usr/bin DISPLAY=:0 WINEDEBUG=-all"
taper "/usr/lib/xorg/Xorg :0 -retro -logfile /tmp/xorg.log > /tmp/xorg.err 2>&1 &"
# le serveur X est pret quand le fond se pose
taper "until lexos-fond 2> /dev/null; do sleep 1; done; lexos-bureau > /tmp/bureau.err 2>&1 & sleep 1; echo bureau-lance"
attendre '^bureau-lance'
echo "==> Le bureau est la. Le bouton Linux/Wine, en bas a droite, change de cote. Ferme la fenetre pour finir."
wait $Q
