#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - le dock de LexOS (lexos-dock), dans une machine a lui, en meme temps que test-x.sh :
#   1. le bureau nu : photo (la barre et son lisere, le dock et ses 4 applications) ;
#   2. la souris sur Terminal : photo (l'icone s'eclaire) ; un clic : lexos-titres lit le titre ;
#   3. ce Terminal agrandi : photo (ni le dock ni la barre ne sont recouverts), et sa taille ;
#   4. un clic sur Horloge, un sur Yeux : leurs fenetres (Bloc-notes : test-wine.sh) ;
#      puis Rechercher, dans la barre : on tape "hor" et Entree ;
#   5. dock.conf passe a 40 applications sans rien redemarrer : photo ; 5 crans de roulette
#      (la 6e est en haut) ; la roulette sur un xterm (lui seul defile) ; jusqu'au bout, un
#      cran de plus (rien ne bouge) ; un clic sur celle du haut (la 31e) ; retour au debut ;
#   6. dock.conf redevient court : le dock aussi.
# Le disque est en -snapshot : rien n'est ecrit sur le vrai.
# Usage : outils/test-dock.sh <disque> <port du moniteur QEMU> [<iso>]
DISQUE=$1
MONITEUR=${2:-15456}
ISO=${3:-build/lexcore.iso}
S=${SORTIE_DOCK:-build/dock}            # le debut du nom des photos et du journal
echo "==> Le dock de LexOS : ses applications, sa place, la roulette ($S.txt, $S-*.ppm)"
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
roulette() {   # $1 crans vers le bas (negatif : vers le haut)
    n=$1; pas=-1; [ $n -lt 0 ] && { n=$((-n)); pas=1; }
    suite=""
    while [ $n -gt 0 ]; do suite="$suite|mouse_move 0 0 $pas"; n=$((n - 1)); done
    ajouter "SUITE=${suite#|}"; ajouter "PAUSE=4"
}
photo() { ajouter "PHOTO=$S-$1.ppm"; }
titres() { ajouter "echo titres-$1; lexos-titres; echo fin-$1"; }

photo nu
souris 988 262; ajouter "PAUSE=3"; photo survol                 # Terminal
clic; ajouter "PAUSE=25"; titres terminal
souris 675 128; clic; ajouter "PAUSE=8"; photo agrandi; titres agrandi    # le bouton Agrandir du Terminal
souris 988 398; clic; ajouter "PAUSE=12"; titres horloge
souris 988 466; clic; ajouter "PAUSE=12"; titres yeux
souris 287 748; clic; ajouter "PAUSE=3"; ajouter "SUITE=sendkey h|sendkey o|sendkey r"; ajouter "PAUSE=2"; photo cherche   # Rechercher
ajouter "SUITE=sendkey ret"; ajouter "PAUSE=12"; titres cherche
ajouter "cp /etc/lexos/dock.conf /tmp/dock.court"
ajouter "i=0; while [ \$i -lt 40 ]; do printf 'App %d | #%02x%02x78 | /usr/bin/xclock -title app%d\\\\n' \$((i+1)) \$((40+5*i)) \$((200-4*i)) \$((i+1)); i=\$((i+1)); done > /etc/lexos/dock.conf"
ajouter "xterm -geometry 40x12+100+150 -e sh -c 'seq 1 200; exec sh' > /dev/null 2>&1 &"
ajouter "PAUSE=25"; photo quarante
souris 980 300; roulette 5; photo cinq                          # la 6e en haut
souris 250 250; roulette -4; photo dehors                       # sur le xterm : lui seul defile
souris 980 300; roulette 40; photo fin
roulette 1; photo fin2                                          # un cran de trop
souris 980 50; clic; ajouter "PAUSE=12"; titres app             # celle du haut
roulette -45; photo debut
roulette -1; photo debut2
ajouter "cp /tmp/dock.court /etc/lexos/dock.conf"; ajouter "PAUSE=6"; photo court
ajouter "cat /tmp/bureau.err; echo fin des erreurs"
IFS='
'
# shellcheck disable=SC2086
set -- $ETAPES
unset IFS
SORTIE=$S.txt MONITEUR=$MONITEUR sh outils/clavier-serie.sh 400 \
   "sh -i" "export PATH=/bin:/usr/bin" \
   "/usr/lib/xorg/Xorg :0 -retro -logfile /tmp/xorg.log > /tmp/xorg.err 2>&1 &" PAUSE=${ATTENTE_X:-60} \
   "export DISPLAY=:0 LEXOS_CALME=1" "lexos-bureau > /tmp/bureau.err 2>&1 &" PAUSE=20 "$@" QEMU=quit | \
   timeout 1200 qemu-system-i386 -m 512 -cdrom "$ISO" -boot d \
     -drive file="$DISQUE",format=raw,if=none,id=disque,snapshot=on -device ahci,id=ahci -device ide-hd,drive=disque,bus=ahci.0 \
     -display none -serial stdio -monitor tcp:127.0.0.1:"$MONITEUR",server,nowait > "$S.txt" 2>&1
tr -d '\r' < "$S.txt" > "$S-net.txt"
echecs=0
dire() { if [ "$1" = 0 ]; then echo "  [ok] $2"; else echo "  [ECHEC] $2"; echecs=$((echecs + 1)); fi; }
entre() { sed -n "/^titres-$1\$/,/^fin-$1\$/p" "$S-net.txt" | grep -avE '^titres-|^fin-'; }
entre terminal | grep -qE '^0 .* \* xterm$'; dire $? "un clic sur Terminal ouvre xterm, avec le clavier ($(entre terminal | tr '\n' ' '))"
# 1024 - 80 (le dock) - 2 bords = 936 ; 768 - 40 (la barre) - 24 (le titre) - 4 = 700
entre agrandi | grep -qE '^0 4 24 936 700 \* xterm$'; dire $? "agrandi, il s'arrete avant le dock et la barre ($(entre agrandi | tr '\n' ' '))"
entre horloge | grep -qE '^0 .* \* xclock$'; dire $? "un clic sur Horloge ouvre xclock ($(entre horloge | tr '\n' ' '))"
entre yeux | grep -qE '^0 .* \* xeyes$'; dire $? "un clic sur Yeux ouvre xeyes ($(entre yeux | tr '\n' ' '))"
entre cherche | grep -qE '^0 .* \* xclock$'; dire $? "Rechercher : \"hor\" puis Entree ouvre l'horloge ($(entre cherche | tr '\n' ' '))"
entre app | grep -qE ' \* app31$'; dire $? "au bout de la liste, un clic sur celle du haut lance la 31e ($(entre app | tr '\n' ' '))"
sed -n '/cat \/tmp\/bureau.err/,/^fin des erreurs/p' "$S-net.txt" | grep -aq "^lexos-"; [ $? -ne 0 ]; dire $? "le bureau n'a rien eu a redire"
python3 outils/photo-dock.py "$S" || echecs=$((echecs + 1))
if [ $echecs -ne 0 ]; then echo "ECHEC : le dock ($echecs)"; exit 1; fi
echo "==> Le dock : tout est juste"
