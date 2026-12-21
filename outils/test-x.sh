#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - le serveur X : Xorg de Debian sur /dev/fb0, la souris (/dev/input/event0),
# le clavier (/dev/input/event1) et xterm sur un pseudo-terminal (/dev/ptmx).
#   1. Xorg demarre, xterm s'ouvre : photo (le pointeur est au centre) ;
#   2. la souris de QEMU bouge : photo (le pointeur a quitte le centre) ;
#   3. le clavier de QEMU tape "touch quebec" + Entree dans xterm : photo (la ligne
#      est dessinee), et le shell de xterm a vraiment cree /quebec.
# Le disque est en -snapshot : rien n'est ecrit sur le vrai.
# Usage : outils/test-x.sh <disque> <port du moniteur QEMU>
DISQUE=$1
MONITEUR=${2:-45454}
DISQUE_AHCI="-drive file=$DISQUE,format=raw,if=none,id=disque,snapshot=on -device ahci,id=ahci -device ide-hd,drive=disque,bus=ahci.0"
echo "==> Le serveur X : Xorg, xterm, la souris et le clavier (build/test-x.txt)"
rm -f build/x-depart.ppm build/x-souris.ppm build/x-texte.ppm
TOUCHES=""
for t in t o u c h spc q u e b e c ret; do TOUCHES="$TOUCHES QEMU=\"sendkey $t\""; done
eval set -- "$TOUCHES"
# shellcheck disable=SC2086
SORTIE=build/test-x.txt MONITEUR=$MONITEUR sh outils/clavier-serie.sh 400 \
   "sh -i" "export PATH=/bin:/usr/bin" \
   "/usr/lib/xorg/Xorg :0 -retro -logfile /tmp/xorg.log > /tmp/xorg.err 2>&1 &" PAUSE=60 \
   "DISPLAY=:0 xterm -geometry 70x20+100+80 > /tmp/xterm.err 2>&1 &" PAUSE=90 PHOTO=build/x-depart.ppm \
   QEMU="mouse_move -60 -60" PAUSE=5 PHOTO=build/x-souris.ppm \
   "$@" PAUSE=15 PHOTO=build/x-texte.ppm \
   "ls /quebec && echo xterm a tape juste" "grep -c 'Clavier' /tmp/xorg.log" \
   "grep -E 'Fatal|\(EE\) .*(fbdev|evdev|FBDEV)' /tmp/xorg.log ; echo fin du journal" PAUSE=3 | \
   timeout 800 qemu-system-i386 -m 512 -cdrom build/lexcore.iso -boot d $DISQUE_AHCI -display none -serial stdio \
     -monitor tcp:127.0.0.1:"$MONITEUR",server,nowait > build/test-x.txt 2>&1
tr -d '\r' < build/test-x.txt > build/test-x-net.txt
echecs=0
verifier() {   # $1 motif attendu, $2 nom
    if grep -aqE "$1" build/test-x-net.txt; then echo "  [ok] $2"; else echo "  [ECHEC] $2"; echecs=$((echecs + 1)); fi
}
verifier "^xterm a tape juste" "le shell de xterm a recu \"touch quebec\" du clavier (evdev) et l'a fait"
verifier "^fin du journal" "Xorg a tourne jusqu'au bout"
if sed -n '/grep -E .Fatal/,/^fin du journal/p' build/test-x-net.txt | grep -aqE "^\[ *[0-9.]+\] (\(EE\)|.*Fatal)"; then
    echo "  [ECHEC] Xorg : une erreur de fbdev, d'evdev ou une erreur fatale (voir build/test-x.txt)"; echecs=$((echecs + 1))
else
    echo "  [ok] Xorg : aucune erreur de l'ecran (fbdev) ni des entrees (evdev)"
fi
python3 outils/photo-x.py build/x-depart.ppm build/x-souris.ppm build/x-texte.ppm || echecs=$((echecs + 1))
if [ $echecs -ne 0 ]; then echo "ECHEC : le serveur X ($echecs)"; exit 1; fi
echo "==> Le serveur X : tout est juste"
