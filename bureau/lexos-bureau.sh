#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexOS - lance le bureau sur le serveur X de DISPLAY : le fond d'ecran, la barre des
# taches, puis le gestionnaire de fenetres. Quand le gestionnaire s'arrete, la barre aussi.
# Usage : lexos-bureau &
# L'heure de l'Est, avec l'heure avancee (la meme regle que src/heure.c)
export TZ="${TZ:-EST5EDT,M3.2.0,M11.1.0}"
lexos-fond || exit 1
lexos-barre &
BARRE=$!
trap 'kill $BARRE $FENETRES 2>/dev/null' TERM INT
lexos-fenetres &
FENETRES=$!
wait $FENETRES
code=$?
kill $BARRE 2>/dev/null
exit $code
