#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - attend que le bureau de LexOS soit vraiment dessine, au lieu d'une pause fixe :
# sans KVM, ou sur une machine chargee, il lui faut plus que 15 secondes.
# Usage : outils/bureau-pret.sh <port du moniteur de QEMU>
# Une photo toutes les 3 secondes, au plus ${ATTENTE_BUREAU:-180} secondes, jusqu'a voir
# l'horloge, les tuiles, le dock et le bouton d'arret (photo-iso.py) ; puis MARGE secondes :
# les programmes du cote Wine et les touches de lexos-fenetres partent en meme temps, sans se montrer.
F=$PWD/build/pret-$1.ppm
debut=$(date +%s)
while :; do
    rm -f "$F"; printf 'screendump %s\n' "$F" | nc -q 2 127.0.0.1 "$1" > /dev/null; sleep 1
    pourquoi=$(python3 "$(dirname "$0")/photo-iso.py" bureau "$F" 2>&1) && break
    if [ $(($(date +%s) - debut)) -ge "${ATTENTE_BUREAU:-180}" ]; then
        echo "  [ECHEC] le bureau n'est pas venu en ${ATTENTE_BUREAU:-180} s ($pourquoi)" >&2; exit 1
    fi
done
echo "  (le bureau est dessine, vu apres $(($(date +%s) - debut)) s)" >&2
rm -f "$F"; sleep "${MARGE:-15}"
