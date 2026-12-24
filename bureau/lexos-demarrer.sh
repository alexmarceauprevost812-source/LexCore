#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexOS - Xorg et le bureau, d'un coup : le noyau le lance avec l'option "bureau" (cle USB).
export PATH=/bin:/usr/bin DISPLAY=:0 WINEDEBUG=-all HOME=/
/usr/lib/xorg/Xorg :0 -retro -logfile /tmp/xorg.log > /tmp/xorg.err 2>&1 &
X=$!
until lexos-fond 2> /dev/null; do          # le serveur X repond quand le fond se pose
    kill -0 $X 2> /dev/null || { echo "Le serveur X n'a pas demarre :"; tail -n 8 /tmp/xorg.err; exit 1; }
    sleep 1
done
lexos-accueil 6 2> /tmp/accueil.err || cat /tmp/accueil.err
echo "Le bureau de LexOS demarre"
lexos-bureau > /tmp/bureau.err 2>&1
code=$?
kill $X
exit $code
