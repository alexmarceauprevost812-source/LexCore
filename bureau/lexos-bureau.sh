#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexOS - lance le bureau sur le serveur X de DISPLAY : le fond d'ecran, le bureau et le
# dock du cote Linux, la barre, le menu, les favoris et l'horloge du cote Wine, puis le gestionnaire
# de fenetres. Quand il s'arrete, eux aussi.
# Usage : lexos-bureau &
# L'heure de l'Est, avec l'heure avancee (la meme regle que src/heure.c)
export TZ="${TZ:-EST5EDT,M3.2.0,M11.1.0}"
lexos-fond || exit 1
AUTRES=""
# Cote Linux : lexos-ecran et lexos-dock-linux. Cote Wine : lexos-barre, lexos-menu, lexos-favoris et lexos-horloge.
# lexos-passage : la petite fenetre quand on change de monde.
for p in lexos-ecran lexos-dock-linux lexos-barre lexos-menu lexos-favoris lexos-horloge lexos-passage; do
    $p &
    AUTRES="$AUTRES $!"
done
trap 'kill $AUTRES $FENETRES 2>/dev/null' TERM INT
lexos-fenetres &
FENETRES=$!
wait $FENETRES
code=$?
kill $AUTRES 2>/dev/null
exit $code
