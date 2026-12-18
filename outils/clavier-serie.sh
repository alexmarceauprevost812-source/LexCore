#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - tape des commandes sur le port serie, comme un humain au clavier.
# Usage : outils/clavier-serie.sh <attente au debut> <commande>... | qemu ... -serial stdio
#   ^C        : Ctrl+C
#   ^D        : Ctrl+D
#   ^T        : Ctrl+T (LexCore affiche l'etat des taches)
#   PAUSE=n   : attendre n secondes de plus
#   le reste  : la commande puis Entree (\033 = Echap, pour vi)
sleep "$1"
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
