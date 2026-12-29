#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - le bureau du cote Linux (lexos-ecran), dans une machine a lui, en meme temps que test-x.sh :
#   1. l'horloge, la date, les tuiles, la barre "chercher" ; 10 secondes plus tard, le script
#      derriere a avance ;
#   2. bureau.conf passe a 2 tuiles (dont une application absente), puis revient : la grille suit ;
#   3. la souris sur Calculatrice : la tuile s'eclaire ; un clic : lexos-titres lit le titre ;
#   4. chercher : "hor" et Entree ; "te", la fleche du bas et Entree (l'editeur) ; Echap et un
#      clic a cote ferment sans rien lancer ; "eteindre" pose d'abord la question ;
#   5. Ctrl+Alt+L : le bureau n'est pas du cote Wine, et il revient ; l'horloge a avance ;
#   6. bureau.conf passe a 20 tuiles : la 2e page, a la roulette, puis la 1re, par sa pastille ;
#   7. la fenetre du passage : elle est la, un 2e Ctrl+Alt+L ne l'attend pas, puis elle s'en va ;
#   8. le bouton d'arret : son menu, puis Echap ;
#   9. la capture d'ecran : Impr. ecran, puis la tuile Capture ; deux photos dans /root/Images, aucune
#      sur le bureau du cote Wine, et le message se montre de ce cote-ci (photo).
# Le disque est en -snapshot : rien n'est ecrit sur le vrai.
# Usage : outils/test-ecran.sh <disque> <port du moniteur QEMU> [<iso>]
DISQUE=$1
MONITEUR=${2:-15458}
ISO=${3:-build/lexcore.iso}
S=${SORTIE_ECRAN:-build/ecran}          # le debut du nom des photos et du journal
echo "==> Le bureau du cote Linux : l'horloge, les tuiles, chercher ($S.txt, $S-*.ppm)"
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
clic() { ajouter "QEMU=mouse_button 1"; ajouter "QEMU=mouse_button 0"; }
photo() { ajouter "PHOTO=$S-$1.ppm"; }
titres() { ajouter "echo titres-$1; lexos-titres; echo fin-$1"; }
touches() { suite=""; for t in "$@"; do suite="$suite|sendkey $t"; done; ajouter "SUITE=${suite#|}"; ajouter "PAUSE=3"; }

photo nu; ajouter "PAUSE=10"; photo script
ajouter "cp /etc/lexos/bureau.conf /tmp/bureau.avant"
ajouter "printf 'Verte | #28c878 | /usr/bin/xclock\\\\nabsente | l-info | /usr/bin/nulle-part\\\\n' > /etc/lexos/bureau.conf"
ajouter "PAUSE=8"; photo deux
ajouter "cp /tmp/bureau.avant /etc/lexos/bureau.conf"; ajouter "PAUSE=8"
# la souris ou le message va venir : il reste tant qu'elle est dessus, la photo ne peut pas le manquer
souris 900 650; ajouter "SUITE=sendkey print"; ajouter "PAUSE=12"; photo capture
souris 132 436; clic; ajouter "PAUSE=12"            # la 9e tuile : la 1re de la 3e rangee
ajouter "echo titres-photos; ls -ln /root/Images; echo --; ls /home/wine/Bureau; echo --; head -c 4 /root/Images/Capture*.png; echo; echo fin-photos"
ajouter "PAUSE=8"
souris 570 214; ajouter "PAUSE=3"; photo survol
clic; ajouter "PAUSE=20"; titres calcul
souris 300 700; clic; ajouter "PAUSE=3"; photo ouvert
touches h o r; photo cherche; touches ret; ajouter "PAUSE=15"; titres horloge
clic; ajouter "PAUSE=2"; touches t e down ret; ajouter "PAUSE=20"; titres editeur
clic; ajouter "PAUSE=2"; touches y e u esc; touches ret; photo echap
clic; ajouter "PAUSE=2"; souris 800 480; clic; ajouter "PAUSE=3"; photo dehors; titres rien
souris 300 700; clic; ajouter "PAUSE=2"; touches e t e i n d r e; touches ret; photo question; touches esc
ajouter "SUITE=sendkey ctrl-alt-l"; ajouter "PAUSE=8"; photo wine
ajouter "SUITE=sendkey ctrl-alt-l"; ajouter "PAUSE=8"; photo retour
ajouter "SUITE=sendkey ctrl-alt-l"; ajouter "PAUSE=2"; photo passe-wine
ajouter "SUITE=sendkey ctrl-alt-l"; ajouter "PAUSE=8"
# aller et revenir en une seconde : la fenetre (6 s ici) est encore la au 2e Ctrl+Alt+L
ajouter "SUITE=sendkey ctrl-alt-l"; ajouter "PAUSE=1"; ajouter "SUITE=sendkey ctrl-alt-l"; ajouter "PAUSE=2"; photo passe-linux; ajouter "PAUSE=8"; photo passe-fini
ajouter "i=1; while [ \$i -le 20 ]; do echo \"t\$i | l-info | /usr/bin/xclock\"; i=\$((i+1)); done > /etc/lexos/bureau.conf"; ajouter "PAUSE=8"; photo pages
souris 735 620; ajouter "SUITE=mouse_move 0 0 -1"; ajouter "PAUSE=4"; photo page2
ajouter "SUITE=mouse_move 0 0 -1"; ajouter "PAUSE=3"; photo page2b
souris 440 746; clic; souris 735 620; ajouter "PAUSE=4"; photo page1
souris 873 107; clic; ajouter "PAUSE=3"; photo arret; touches esc; photo arret2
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
   "/usr/lib/xorg/Xorg :0 -retro -logfile /tmp/xorg.log > /tmp/xorg.err 2>&1 &" PAUSE=${ATTENTE_X:-60} \
   "export DISPLAY=:0 LEXOS_PASSAGE=6000" "lexos-bureau > /tmp/bureau.err 2>&1 &" BUREAU "$@" QEMU=quit | \
   timeout 1200 qemu-system-i386 -m 512 -cdrom "$ISO" -boot d \
     -drive file="$DISQUE",format=raw,if=none,id=disque,snapshot=on -device ahci,id=ahci -device ide-hd,drive=disque,bus=ahci.0 \
     -display none -serial stdio -monitor tcp:127.0.0.1:"$MONITEUR",server,nowait > "$S.txt" 2>&1
tr -d '\r' < "$S.txt" > "$S-net.txt"
echecs=0
dire() { if [ "$1" = 0 ]; then echo "  [ok] $2"; else echo "  [ECHEC] $2"; echecs=$((echecs + 1)); fi; }
entre() { sed -n "/^titres-$1\$/,/^fin-$1\$/p" "$S-net.txt" | grep -avE '^titres-|^fin-'; }
entre calcul | grep -qE '^0 .* \* (xcalc|Calculator)$'; dire $? "un clic sur la tuile Calculatrice ouvre xcalc, avec le clavier ($(entre calcul | tr '\n' ' '))"
entre horloge | grep -qE '^0 .* \* xclock$'; dire $? "chercher : \"hor\" puis Entree ouvre l'horloge ($(entre horloge | tr '\n' ' '))"
entre editeur | grep -qE '^0 .* \* xedit$'; dire $? "\"te\", la fleche du bas et Entree : le deuxieme, l'editeur ($(entre editeur | tr '\n' ' '))"
[ "$(entre rien)" = "$(entre editeur)" ]; dire $? "Echap, puis un clic a cote : rien n'est lance"
f=$(entre photos)
[ "$(echo "$f" | grep -cE -- "^-rw-r--r-- +1 0 +0 +[0-9]{5,} .* Capture [0-9-]+ [0-9hm]+( \(2\))?\.png$")" = 2 ] && echo "$f" | grep -aq "PNG" \
    && ! echo "$f" | grep -q "\.capture" && ! echo "$f" | sed -n '/^--$/,/^--$/p' | grep -q "Capture"
dire $? "Impr. ecran, puis la tuile Capture : deux images PNG dans /root/Images, aucune du cote Wine ($(echo "$f" | grep -ao "Capture[^/]*png" | tr '\n' ' '))"
sed -n '/cat \/tmp\/bureau.err/,/^fin des erreurs/p' "$S-net.txt" | grep -aq "^lexos-"; [ $? -ne 0 ]; dire $? "le bureau n'a rien eu a redire"
python3 outils/photo-ecran.py "$S" || echecs=$((echecs + 1))
if [ $echecs -ne 0 ]; then echo "ECHEC : le bureau du cote Linux ($echecs)"; exit 1; fi
echo "==> Le bureau du cote Linux : tout est juste"
