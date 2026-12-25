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
#   PHOTO=f   : photo de l'ecran dans le fichier f (screendump par le moniteur de
#               QEMU, sur 127.0.0.1:$MONITEUR, 15454 par defaut)
#   QEMU=c    : la commande c au moniteur de QEMU (ex. "mouse_move 10 20")
#   SUITE=a|b : plusieurs commandes au moniteur, par une seule connexion, toutes les 0,2 s
#   BUREAU    : attendre que le bureau de LexOS soit dessine (outils/bureau-pret.sh)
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
# Le moniteur de QEMU : au plus 5 s pour s'y brancher. S'il ne repond plus, on le dit au lieu d'attendre
# deux minutes a chaque pas sans rien dire. Avec SORTIE, l'heure de chaque pas va dans <SORTIE>-pas.txt :
# quand un essai fige sur une autre machine, on voit ou.
moniteur() { nc -w 5 -q "$1" 127.0.0.1 "${MONITEUR:-15454}" > /dev/null || [ "$c" = QEMU=quit ] || echo "  [moniteur] QEMU ne repond pas ($c)" >&2; }
PAS=""; [ -n "${SORTIE:-}" ] && PAS="${SORTIE%.txt}-pas.txt" && : > "$PAS"
for c in "$@"; do
    [ -n "$PAS" ] && printf '%s %.60s\n' "$(date +%T)" "$c" >> "$PAS"
    case "$c" in
        "^C") printf '\003' ;;
        "^D") printf '\004' ;;
        "^T") printf '\024' ;;
        PAUSE=*) sleep "${c#PAUSE=}"; continue ;;
        BUREAU) sh "$(dirname "$0")/bureau-pret.sh" "${MONITEUR:-15454}"; continue ;;
        PHOTO=*) rm -f "${c#PHOTO=}"
                 printf 'screendump %s\n' "${c#PHOTO=}" | moniteur 2
                 sleep 1; continue ;;
        QEMU=*)  printf '%s\n' "${c#QEMU=}" | moniteur 1
                 sleep 0.5; continue ;;
        SUITE=*) printf '%s\n' "${c#SUITE=}" | tr '|' '\n' | while IFS= read -r l; do printf '%s\n' "$l"; sleep 0.2; done |
                     moniteur 1
                 continue ;;
        *) printf '%b\r' "$c" ;;
    esac
    sleep 1.5
done
sleep 1
