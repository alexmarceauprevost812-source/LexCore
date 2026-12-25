#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - le bureau du cote Wine, apres test-fichiers.sh, dans une machine a lui :
#   1. tirer lettre.txt sur la corbeille : il y est ; lexos-corbeille, Ramener : il revient ;
#      Vider, un clic : rien ne part ; un deuxieme : la corbeille est vide ;
#   2. lexos-message : le message parait en bas a droite (photo), puis repart tout seul (photo) ;
#   3. lexos-capture -une : une vraie image PNG sur le bureau, a l'utilisateur wine, sans fichier cache ;
#   4. le bouton de l'Atelier : le classeur s'ouvre (photo) ; une note, une chose a faire : elles sont
#      sur le disque, a wine. Deux liens pieges, poses d'avance sous les noms « .neuf », ne sont pas
#      suivis (sur.h) : le fichier vise n'a pas change, celui qui n'existait pas n'existe toujours pas ;
#   5. lexos-parametres -verrou : Choisir, le code deux fois : /etc/lexos/verrou, lisible par root seul,
#      sans le code dedans ;
#   6. Alt+Tab passe a l'autre fenetre ; Ctrl+Alt+2 : un bureau vide (photo) ; Ctrl+Alt+1 : on revient ;
#   7. Ctrl+Alt+V verrouille (photo) ; un mauvais code : toujours verrouille ; le bon : le bureau.
# Le disque est en -snapshot : rien n'est ecrit sur le vrai.
# Usage : outils/test-bureau-wine.sh <disque> <port du moniteur QEMU> [<iso>]
DISQUE=$1
MONITEUR=${2:-15456}
ISO=${3:-build/lexcore.iso}
S=${SORTIE_BUREAU_WINE:-build/bureau-wine}    # le debut du nom des photos et du journal
echo "==> Le bureau du cote Wine : corbeille, messages, captures, Atelier, verrou, bureaux ($S.txt, $S-*.ppm)"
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
lire() { ajouter "echo lu-$1; $2; echo fin-$1"; }
prendre() { ajouter "QEMU=mouse_button 1"; }
lacher() { ajouter "QEMU=mouse_button 0"; ajouter "PAUSE=3"; }
B=/home/wine/Bureau; K=/home/wine/Corbeille; A=/home/wine/Atelier
ajouter "echo un > $B/lettre.txt; echo rebut > $K/rebut.txt; echo secret > /etc/victime; mkdir -p $A; ln -s /etc/victime $A/notes.txt.neuf; ln -s /tmp/absent $A/a-faire.txt.neuf"
touches ctrl-alt-w; ajouter "PAUSE=6"; photo avant
souris 281 60; prendre; souris 330 75; souris 390 60; ajouter "PAUSE=1"; lacher     # lettre.txt, sur la corbeille
lire jete "ls $B; echo --; ls $K"
ajouter "lexos-corbeille > /dev/null 2>&1 &"; ajouter "PAUSE=5"
lire corbeille "lexos-titres"
souris 550 230; clic                                              # Ramener
lire ramene "ls $B; echo --; ls $K; echo vu"
souris 550 176; clic                                              # Vider, une fois
lire vider1 "ls $K"
clic; ajouter "PAUSE=2"                                           # et une deuxieme
lire vider2 "ls $K; echo corbeille-lue"
ajouter "lexos-message image Bonjour essai; echo code-message=\$?"; ajouter "PAUSE=2"; photo message
ajouter "PAUSE=9"; photo parti
lire capture "lexos-capture -une; echo code-capture=\$?; ls -lna $B; head -c 4 $B/Capture*.png; echo"
ajouter "PAUSE=8"
souris 50 748; clic; photo atelier                                # le bouton de l'Atelier
souris 38 224; clic; souris 250 300; clic; touches a b c          # Notes
souris 38 162; clic; souris 250 300; clic; touches l a i t ret    # A faire
souris 50 748; clic; ajouter "PAUSE=3"; photo ferme
lire atelier "ls -ln $A; cat $A/notes.txt; echo; cat $A/a-faire.txt; echo ==; cat /etc/victime; ls /tmp/absent; echo vu"
ajouter "lexos-parametres -verrou > /dev/null 2>&1 &"; ajouter "PAUSE=6"
lire parametres "lexos-titres"
souris 872 212; clic; touches a b c d ret; touches a b c d ret; ajouter "PAUSE=3"
lire verrou "ls -l /etc/lexos/verrou; grep -c abcd /etc/lexos/verrou; echo vu"
touches alt-tab
lire tab "lexos-titres"
touches ctrl-alt-2; photo bureau2
touches ctrl-alt-1; photo bureau1
touches ctrl-alt-v; ajouter "PAUSE=6"; photo verrouille
touches x y z w ret; photo mauvais
touches a b c d ret; ajouter "PAUSE=3"; photo ouvert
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
   "export DISPLAY=:0 LEXOS_VEILLE=0" "lexos-bureau > /tmp/bureau.err 2>&1 &" BUREAU "$@" QEMU=quit | \
   timeout 1200 qemu-system-i386 -m 512 -cdrom "$ISO" -boot d \
     -drive file="$DISQUE",format=raw,if=none,id=disque,snapshot=on -device ahci,id=ahci -device ide-hd,drive=disque,bus=ahci.0 \
     -display none -serial stdio -monitor tcp:127.0.0.1:"$MONITEUR",server,nowait > "$S.txt" 2>&1
tr -d '\r' < "$S.txt" > "$S-net.txt"
echecs=0
dire() { if [ "$1" = 0 ]; then echo "  [ok] $2"; else echo "  [ECHEC] $2"; echecs=$((echecs + 1)); fi; }
entre() { sed -n "/^lu-$1\$/,/^fin-$1\$/p" "$S-net.txt" | grep -avE '^lu-|^fin-|^\[trace\]'; }
ligne() { entre "$1" | tr -s '\n' ' '; }
j=$(ligne jete)
! echo "${j%%--*}" | grep -q "lettre.txt" && echo "${j#*--}" | grep -q "lettre.txt"; dire $? "tirer lettre.txt sur la corbeille : il y est, plus sur le bureau ($j)"
entre corbeille | grep -qE '^1 .* 560 400 \* Corbeille$'; dire $? "lexos-corbeille ouvre sa fenetre, avec le clavier ($(ligne corbeille))"
r=$(ligne ramene)
echo "${r%%--*}" | grep -q "lettre.txt" && ! echo "${r#*--}" | grep -q "lettre.txt" && echo "$r" | grep -q "vu"; dire $? "Ramener : lettre.txt est revenu sur le bureau ($r)"
ligne vider1 | grep -q "rebut.txt"; dire $? "Vider, un seul clic : rien n'est efface ($(ligne vider1))"
v=$(ligne vider2)
echo "$v" | grep -q "corbeille-lue" && ! echo "$v" | grep -q "rebut"; dire $? "Vider, le deuxieme clic : la corbeille est vide ($v)"
grep -aq "^code-message=0" "$S-net.txt"; dire $? "lexos-message : quelqu'un est la pour le montrer"
c=$(ligne capture)
echo "$c" | grep -q "code-capture=0" && echo "$c" | grep -qE -- "-rw-r--r-- +1 1000 +1000 +[0-9]{5,} .* Capture [0-9-]+ [0-9hm]+\.png" && echo "$c" | grep -aq "PNG" && ! echo "$c" | grep -q " \.capture"
dire $? "lexos-capture -une : une image PNG sur le bureau, a wine, sans fichier cache ($(echo "$c" | grep -ao "Capture[^/]*png" | head -1))"
a=$(ligne atelier)
echo "$a" | grep -qE -- "-rw-r--r-- +1 1000 +1000 +3 .* notes.txt abc " ; dire $? "l'Atelier, Notes : « abc » est sur le disque, a wine"
echo "$a" | grep -qE "1000 +1000 .* a-faire.txt" && echo "$a" | grep -q "\[ \] lait"; dire $? "l'Atelier, A faire : « lait » est sur le disque, a wine"
echo "${a#*==}" | grep -q "^ *secret " && ! echo "$a" | grep -q "neuf" && echo "$a" | grep -q "absent: No such file" && echo "$a" | grep -q "vu"
dire $? "les deux liens pieges ne sont pas suivis : /etc/victime n'a pas change, /tmp/absent n'existe pas (${a#*==})"
entre parametres | grep -qE '^1 .* 880 600 \* Param'; dire $? "lexos-parametres -verrou ouvre les Parametres ($(ligne parametres))"
w=$(ligne verrou)
echo "$w" | grep -qE -- "^-rw------- +1 root +root .*/etc/lexos/verrou 0 vu"; dire $? "le code choisi : /etc/lexos/verrou, lisible par root seul, sans le code dedans ($w)"
entre tab | grep -qE '\* Corbeille$' && entre tab | grep -qE '600 Param'; dire $? "Alt+Tab : le clavier passe a la Corbeille ($(ligne tab))"
sed -n '/cat \/tmp\/bureau.err/,/^fin des erreurs/p' "$S-net.txt" | grep -aq "^lexos-"; [ $? -ne 0 ]; dire $? "le bureau n'a rien eu a redire"
python3 outils/photo-bureau-wine.py "$S" || echecs=$((echecs + 1))
if [ $echecs -ne 0 ]; then echo "ECHEC : le bureau du cote Wine ($echecs)"; exit 1; fi
echo "==> Le bureau du cote Wine : tout est juste"
