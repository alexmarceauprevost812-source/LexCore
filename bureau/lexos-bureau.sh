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
# Des deux cotes : lexos-capture (les photos de l'ecran). Cote Linux : lexos-ecran et lexos-dock-linux. Cote Wine : lexos-barre, lexos-menu, lexos-favoris, lexos-horloge,
# lexos-icones-bureau (les icones et la corbeille), lexos-message (les petits messages), lexos-capture (les photos
# de l'ecran), lexos-alttab, lexos-veille (la veille et le verrou) et lexos-atelier (le panneau de gauche).
# lexos-passage : la petite fenetre quand on change de monde.
for p in lexos-ecran lexos-dock-linux lexos-barre lexos-atelier lexos-menu lexos-favoris lexos-horloge lexos-icones-bureau \
         lexos-message lexos-capture lexos-alttab lexos-veille lexos-passage; do
    $p &
    AUTRES="$AUTRES $!"
done
# La souris pour gaucher et la repetition du clavier, comme choisi dans Parametres ; il se termine aussitot.
# Pas avant les autres : seul sur le serveur X, il le ferait repartir a neuf en le quittant, et le fond
# d'ecran que lexos-fond vient d'y laisser serait perdu.
# Avant eux, le vrai plan du clavier (celui de xorg.conf) : sans lui, le serveur X en montre un autre jusqu'a la
# premiere touche, ou Impr. ecran porte le numero de la fleche du haut, et lexos-capture prendrait la mauvaise.
(sleep 2; setxkbmap -rules evdev -model pc105 -layout ca 2> /dev/null; lexos-parametres -appliquer) &
trap 'kill $AUTRES $FENETRES 2>/dev/null' TERM INT
lexos-fenetres &
FENETRES=$!
wait $FENETRES
code=$?
kill $AUTRES 2>/dev/null
exit $code
