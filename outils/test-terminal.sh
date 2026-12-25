#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - LexOS Pro Terminal, le terminal du cote Linux (lexos-pro-terminal), apres test-dock.sh, dans une machine a lui :
#   1. il s'ouvre dans la maison ; « zorglub » : l'erreur est dite en francais ; photo ;
#   2. Ctrl+B D : deux volets, le neuf dans le meme dossier (/etc) ; chacun a la moitie des colonnes ;
#   3. Ctrl+B fleche, puis un clic : le clavier suit, dans un sens et dans l'autre ;
#   4. un sleep : le bateau le dit ; photo ; Ctrl+C l'arrete ;
#   5. on tire le trait entre les volets : les colonnes suivent ;
#   6. Parametres : Jour, puis Ctrl+= : photo ; les couleurs, la taille, et le fichier des reglages ;
#   7. Ctrl+B T : un onglet ; Ctrl+B 1 y revient ; « exit » ferme un volet ;
#   8. Fermer : il ne reste ni fenetre, ni shell.
# Chaque volet se nomme (v=a, v=b...) : ce qu'il ecrit porte son nom.
# Le disque est en -snapshot : rien n'est ecrit sur le vrai.
# Usage : outils/test-terminal.sh <disque> <port du moniteur QEMU> [<iso>]
DISQUE=$1
MONITEUR=${2:-15456}
ISO=${3:-build/lexcore.iso}
S=${SORTIE_TERMINAL:-build/terminal}    # le debut du nom des photos et du journal
echo "==> LexOS Pro Terminal : les volets, les onglets, les couleurs, la taille ($S.txt, $S-*.ppm)"
rm -f "$S"-*.ppm

ETAPES=""
X=512; Y=384
ajouter() { ETAPES="$ETAPES$1
"; }
souris() {
    dx=$(($1 - X)); dy=$(($2 - Y)); X=$1; Y=$2; suite=""
    while [ $dx -ne 0 ] || [ $dy -ne 0 ]; do
        sx=$dx; [ $sx -gt 100 ] && sx=100; [ $sx -lt -100 ] && sx=-100
        sy=$dy; [ $sy -gt 100 ] && sy=100; [ $sy -lt -100 ] && sy=-100
        suite="$suite|mouse_move $sx $sy"; dx=$((dx - sx)); dy=$((dy - sy))
    done
    ajouter "SUITE=${suite#|}"
}
clic() { ajouter "QEMU=mouse_button 1"; ajouter "QEMU=mouse_button 0"; ajouter "PAUSE=3"; }
photo() { ajouter "PHOTO=$S-$1.ppm"; }
touches() { suite=""; for t in "$@"; do suite="$suite|sendkey $t"; done; ajouter "SUITE=${suite#|}"; ajouter "PAUSE=${PAUSE_TOUCHES:-3}"; }
taper() {    # une touche par lettre, puis Entree (le clavier est canadien-francais : $ est Maj+4)
    # shellcheck disable=SC2046
    touches $(echo "$1" | sed 's/./& /g; s/   / spc /g; s/\$/shift-4/g; s/=/equal/g; s/\./dot/g') ret
}
lire() { ajouter "echo lu-$1; $2; echo fin-$1"; }
P="for n in 0 1 2 3; do [ -e /dev/pts/\$n ] && stty -F /dev/pts/\$n size; done"

lire avant "$P"
souris 984 294; clic; ajouter "PAUSE=20"                         # Terminal, dans le dock
lire ouvert "lexos-titres; $P"
taper "v=a"; taper "touch maison"; taper "zorglub"; photo erreur
taper "cd .."; taper "cd etc"
touches ctrl-b d; ajouter "PAUSE=12"
lire divise "$P"
taper "v=b"; taper "touch q1\$v"                                 # dans /etc, comme le volet divise
touches ctrl-b left; taper "touch q2\$v"
souris 700 600; clic; taper "touch q3\$v"
taper "sleep 600"; photo travaille; touches ctrl-c; taper "touch q4\$v"; photo repos
souris 494 400; ajouter "QEMU=mouse_button 1"; souris 440 410; souris 344 410; ajouter "QEMU=mouse_button 0"; ajouter "PAUSE=3"
lire tire "$P"
souris 840 160; clic; photo menu                                 # Parametres
souris 700 227; clic                                             # Jour
souris 500 400; clic                                             # ailleurs : le menu se referme
photo jour
touches ctrl-equal
lire taille "$P; cat /root/.config/lexos/pro-terminal"
touches ctrl-b t; ajouter "PAUSE=12"; taper "v=c"; taper "touch q5\$v"; photo onglets
touches ctrl-b 1; taper "touch q6\$v"
taper "exit"; ajouter "PAUSE=3"; taper "touch q7\$v"; photo reste
lire fichiers "ls /etc/q* /root"
souris 912 128; clic; ajouter "PAUSE=6"
lire ferme "lexos-titres; $P"
ajouter "cat /tmp/bureau.err; echo fin des erreurs"
IFS='
'
# shellcheck disable=SC2086
set -- $ETAPES
unset IFS
# Le journal de l'essai d'avant dit deja "LexCore est pret" : clavier-serie.sh taperait trop tot
rm -f "$S.txt"
SORTIE=$S.txt MONITEUR=$MONITEUR sh outils/clavier-serie.sh 400 \
   "sh -i" "export PATH=/bin:/usr/bin" \
   "/usr/lib/xorg/Xorg :0 -retro -logfile /tmp/xorg.log > /tmp/xorg.err 2>&1 &" PAUSE="${ATTENTE_X:-60}" \
   "export DISPLAY=:0 LEXOS_CALME=1" "lexos-bureau > /tmp/bureau.err 2>&1 &" BUREAU "$@" QEMU=quit | \
   timeout 1200 qemu-system-i386 -m 512 -cdrom "$ISO" -boot d \
     -drive file="$DISQUE",format=raw,if=none,id=disque,snapshot=on -device ahci,id=ahci -device ide-hd,drive=disque,bus=ahci.0 \
     -display none -serial stdio -monitor tcp:127.0.0.1:"$MONITEUR",server,nowait > "$S.txt" 2>&1
tr -d '\r' < "$S.txt" > "$S-net.txt"
echecs=0
dire() { if [ "$1" = 0 ]; then echo "  [ok] $2"; else echo "  [ECHEC] $2"; echecs=$((echecs + 1)); fi; }
entre() { sed -n "/^lu-$1\$/,/^fin-$1\$/p" "$S-net.txt" | grep -avE '^lu-|^fin-|^\[trace\]'; }
colonnes() { entre "$1" | awk 'NF == 2 && $1 + 0 > 0 && $2 + 0 > 0 { printf "%s%s", s, $2; s = " " }'; }
nombre() { # shellcheck disable=SC2046
    set -- $(colonnes "$1"); echo $#; }
[ "$(nombre avant)" = 0 ] && entre ouvert | grep -qE '^0 64 140 860 560 \* LexOS Pro Terminal$' && [ "$(nombre ouvert)" = 1 ]
dire $? "un clic sur Terminal l'ouvre, avec le clavier et un shell ($(entre ouvert | tr '\n' ' '))"
# shellcheck disable=SC2046
set -- $(colonnes ouvert) $(colonnes divise) $(colonnes tire) $(colonnes taille) 0 0 0 0 0 0 0
[ "$(nombre divise)" = 2 ] && [ $(($2 * 2)) -gt $(($1 - 8)) ] && [ $(($2 * 2)) -le "$1" ] && [ $(($2 - $3)) -le 1 ] && [ $(($3 - $2)) -le 1 ]
dire $? "Ctrl+B D : deux volets, la moitie des colonnes chacun ($1, puis $2 et $3)"
[ "$(nombre tire)" = 2 ] && [ $(($2 - $4)) -gt 12 ] && [ $(($5 - $3)) -gt 12 ]
dire $? "le trait tire a gauche : un volet perd des colonnes, l'autre les gagne ($4 et $5)"
[ "$(nombre taille)" = 2 ] && [ "$6" -lt "$4" ] && [ "$7" -lt "$5" ] && entre taille | grep -q '^jour 15$'
dire $? "Ctrl+= grossit le texte des deux volets ($6 et $7 colonnes), et les reglages sont gardes ($(entre taille | tail -n 1))"
f=$(entre fichiers | tr -s ' \n' ' ')
for q in "q1b:le volet neuf part dans le meme dossier, et il a le clavier" "q2a:Ctrl+B fleche gauche : le clavier passe a gauche" "q3b:un clic a droite : le clavier y revient" \
         "q4b:Ctrl+C arrete la commande, pas le volet" "q6b:Ctrl+B 1 : le premier onglet a repris le clavier" "q7a:exit ferme le volet, et son voisin a le clavier"; do
    echo "$f" | grep -q "/etc/${q%%:*} "; dire $? "${q#*:} (${q%%:*})"
done
echo "$f" | grep -q "maison.* q5c\|q5c.* maison\|maison q5c"; dire $? "Ctrl+B T : un onglet neuf, dans la maison, avec le clavier (q5c)"
[ -z "$(entre ferme)" ]; dire $? "Fermer : plus de fenetre, et plus un seul shell ($(entre ferme | tr '\n' ' '))"
sed -n '/cat \/tmp\/bureau.err/,/^fin des erreurs/p' "$S-net.txt" | grep -aq "^lexos-"; [ $? -ne 0 ]; dire $? "le bureau n'a rien eu a redire"
python3 outils/photo-terminal.py "$S" || echecs=$((echecs + 1))
if [ $echecs -ne 0 ]; then echo "ECHEC : LexOS Pro Terminal ($echecs)"; exit 1; fi
echo "==> LexOS Pro Terminal : tout est juste"
