#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - tape des commandes sur le port serie, comme un humain au clavier.
# Usage : outils/clavier-serie.sh <attente au debut> <commande>... | qemu ... -serial stdio
#   Si SORTIE nomme le fichier ou va ce que LexCore affiche, l'attente du debut
#   finit des que LexCore est pret (au plus <attente> secondes) : une machine
#   lente (la CI de GitHub) ne perd pas les premieres commandes.
#   ^C        : Ctrl+C
#   ^D        : Ctrl+D
#   ^T        : Ctrl+T (LexCore affiche l'etat des taches)
#   PAUSE=n   : attendre n secondes de plus
#   le reste  : la commande puis Entree (\033 = Echap, pour vi)
if [ -n "${SORTIE:-}" ]; then
    t=0
    until [ -f "$SORTIE" ] && grep -aq "LexCore est pret" "$SORTIE"; do
        sleep 1; t=$((t + 1)); [ $t -ge "$1" ] && break
    done
    sleep 3
else
    sleep "$1"
fi
shift
for c in "$@"; do
    case "$c" in
        "^C") printf '\003' ;;
        "^D") printf '\004' ;;
        "^T") printf '\024' ;;
        PAUSE=*) sleep "${c#PAUSE=}"; continue ;;
        *) printf '%b\r' "$c" ;;
    esac
    sleep 1.5
done
sleep 1
