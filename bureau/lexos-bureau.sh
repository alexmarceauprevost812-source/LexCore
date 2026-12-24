#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexOS - lance le bureau sur le serveur X de DISPLAY : le fond d'ecran, le
# bureau Linux (horloge, tuiles), la barre des taches et le dock, puis le gestionnaire de fenetres. Quand il s'arrete, eux aussi.
# Usage : lexos-bureau &
# L'heure de l'Est, avec l'heure avancee (la meme regle que src/heure.c)
export TZ="${TZ:-EST5EDT,M3.2.0,M11.1.0}"
lexos-fond || exit 1
lexos-ecran &
ECRAN=$!
lexos-barre &
BARRE=$!
lexos-dock &
DOCK=$!
trap 'kill $ECRAN $BARRE $DOCK $FENETRES 2>/dev/null' TERM INT
lexos-fenetres &
FENETRES=$!
wait $FENETRES
code=$?
kill $ECRAN $BARRE $DOCK 2>/dev/null
exit $code
