#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - le serveur X : Xorg de Debian sur /dev/fb0, la souris (/dev/input/event0),
# le clavier (/dev/input/event1), le bureau de LexOS (lexos-bureau) et deux
# xterm sur des pseudo-terminaux (/dev/ptmx), l'un dans /tmp/a, l'autre dans /tmp/b.
#   1. Xorg, le fond, le gestionnaire et les xterm demarrent : photo (le fond de
#      LexOS, deux fenetres avec leur barre de titre, une seule a le clavier) ;
#   2. la souris de QEMU va sur la barre de titre de A : photo (le pointeur a quitte
#      le centre) ;
#   3. elle tire cette barre de +60+40 : photo (la fenetre A a suivi) ;
#   4. clic dans B, pointeur pose sur A, le clavier de QEMU tape "touch quebec" : le
#      clavier est alle a B (cliquee), le texte y est dessine (photo) et c'est le
#      shell de B qui cree /tmp/b/quebec ;
#   5. clic dans A, pointeur pose sur B, "touch beta" : /tmp/a/beta ;
#   6. clic sur le bouton Fermer de B : photo (B est partie) ;
#      elle tire le coin en bas a droite de A de +43+54, puis son bord gauche de -30 :
#      photo (A a grandi, par lettres entieres), et le terminal de A le sait (stty size) ;
#   7. clic sur le bouton Reduire de A : photo (A est cachee, sa tuile reste dans le
#      dock) ; clic sur cette tuile : photo (A est revenue), et "touch gamma"
#      cree /tmp/a/gamma : elle a repris le clavier ;
#   8. clic sur le bouton Agrandir de A : photo (A couvre l'ecran, sauf le dock) ;
#   9. la souris sur Terminal, dans le dock : photo (son nom) ; un clic : photo (LexOS Pro
#      Terminal, et sa tuile dans le dock), et "touch delta" cree /root/delta ;
#  10. les deux cotes : un xterm nomme "essai.exe" passe pour un programme de Wine ; il
#      s'ouvre du cote Wine (photo). Ctrl+Alt+L : retour du cote Linux (photo), le clavier
#      revient au Terminal ("touch retour" cree /root/retour). Ctrl+Alt+L encore : photo, et
#      "touch encore" cree /tmp/c/encore. Le L du centre : photo (le menu
#      du cote Wine), la souris sur Fichiers : photo (son icone s'est ouverte), Echap ;
#      la souris collee au bord droit : 12 photos en 2,4 s (les favoris restent sortis) ;
#      sur Fichiers : photo (les favoris sont sortis, l'icone est en train
#      de s'ouvrir), photo (ouverte) ; la souris sur Terminal : photo (Fichiers s'est refermee,
#      Terminal est soulevee). LEXOS_VIE : 14 s au lieu de 0,42, pour la photo du milieu.
#      Un clic sur l'heure : photo (l'horloge a aiguilles), encore un : photo (refermee) ; ouverte, elle s'en va avec le cote Wine.
#      Ctrl+Alt+W fait comme Ctrl+Alt+L : retour (photo) ;
#  11. le bouton d'arret du bureau, Eteindre : photo (il demande de recliquer, la machine tourne encore) ;
#      encore un clic : les programmes finissent, et le courant est coupe.
# LEXOS_CALME : le script du bureau est ecrit d'un coup ; le fond se compare alors point
# pour point d'une photo a l'autre (l'animation : outils/test-ecran.sh).
# Le disque est en -snapshot : rien n'est ecrit sur le vrai.
# Usage : outils/test-x.sh <disque> <port du moniteur QEMU>
DISQUE=$1
MONITEUR=${2:-15454}
DISQUE_AHCI="-drive file=$DISQUE,format=raw,if=none,id=disque,snapshot=on -device ahci,id=ahci -device ide-hd,drive=disque,bus=ahci.0"
echo "==> Le serveur X : Xorg, le bureau de LexOS, xterm, la souris et le clavier (build/test-x.txt)"
rm -f build/x-depart.ppm build/x-souris.ppm build/x-deplace.ppm build/x-texte.ppm build/x-ferme.ppm build/x-agrandi.ppm \
   build/x-reduit.ppm build/x-revenu.ppm build/x-menu.ppm build/x-terminal.ppm build/x-tire.ppm build/x-question.ppm \
   build/x-wine.ppm build/x-linux.ppm build/x-wine2.ppm build/x-bouton.ppm build/x-nu.ppm build/x-nu-wine.ppm build/x-menu-wine.ppm build/x-favoris.ppm \
   build/x-horloge.ppm build/x-refermee.ppm build/x-vie-menu.ppm build/x-vie-ouvert.ppm build/x-vie-autre.ppm build/x-bord-*.ppm

ETAPES=""               # les commandes pour clavier-serie.sh, une par ligne
X=512; Y=384            # Xorg met le pointeur au centre de l'ecran (1024 x 768)
ajouter() { ETAPES="$ETAPES$1
"; }
souris() {   # aller en ($1, $2) par pas de 100 au plus : la file PS/2 de QEMU ne garde pas un grand saut
    dx=$(($1 - X)); dy=$(($2 - Y)); X=$1; Y=$2; suite=""
    while [ $dx -ne 0 ] || [ $dy -ne 0 ]; do
        sx=$dx; [ $sx -gt 100 ] && sx=100; [ $sx -lt -100 ] && sx=-100
        sy=$dy; [ $sy -gt 100 ] && sy=100; [ $sy -lt -100 ] && sy=-100
        suite="$suite|mouse_move $sx $sy"; dx=$((dx - sx)); dy=$((dy - sy))
    done
    ajouter "SUITE=${suite#|}"
}
clavier() {  # une touche par lettre, puis Entree
    suite=""
    for t in $(echo "$1" | sed 's/./& /g; s/   / spc /g'); do suite="$suite|sendkey $t"; done
    ajouter "SUITE=${suite#|}|sendkey ret"
}
clic() { ajouter "QEMU=mouse_button 1"; ajouter "QEMU=mouse_button 0"; ajouter "PAUSE=3"; }
# le cadre d'une fenetre en +x+y commence en (x-4, y-24), et finit 4 plus loin qu'elle
souris 200 66;  ajouter "PAUSE=2"; ajouter "PHOTO=build/x-souris.ppm"         # sur la barre de titre de A
ajouter "QEMU=mouse_button 1"; souris 230 86; souris 260 106; ajouter "QEMU=mouse_button 0"
ajouter "PAUSE=5"; ajouter "PHOTO=build/x-deplace.ppm"                           # A est en +160+120
souris 700 200; clic                                                            # clic dans B
souris 300 250; ajouter "PAUSE=2"; clavier "touch quebec"                       # pointeur sur A
ajouter "PAUSE=10"; ajouter "PHOTO=build/x-texte.ppm"
clic                                                                            # clic dans A
souris 700 200; ajouter "PAUSE=2"; clavier "touch beta"; ajouter "PAUSE=8"     # pointeur sur B
souris 904 68;  clic; ajouter "PAUSE=5"; ajouter "PHOTO=build/x-ferme.ppm"     # Fermer de B
souris 517 346; ajouter "QEMU=mouse_button 1"; souris 560 400; ajouter "QEMU=mouse_button 0"; ajouter "PAUSE=2"   # le coin de A
souris 157 250; ajouter "QEMU=mouse_button 1"; souris 127 250; ajouter "QEMU=mouse_button 0"                      # son bord gauche
souris 700 200; ajouter "PAUSE=5"; ajouter "PHOTO=build/x-tire.ppm"            # A va de (132,96) a (560,400)
ajouter "stty -F /dev/pts/0 size; stty -F /dev/pts/1 size; echo fin de taille"
souris 502 108; clic; ajouter "PAUSE=5"; ajouter "PHOTO=build/x-reduit.ppm"    # Reduire de A
souris 984 504; clic; ajouter "PAUSE=5"; ajouter "PHOTO=build/x-revenu.ppm"    # A dans le dock (la 5e tuile sur 5)
clavier "touch gamma"; ajouter "PAUSE=5"
souris 523 108; clic; ajouter "PAUSE=8"; ajouter "PHOTO=build/x-agrandi.ppm"   # Agrandir de A
souris 984 264; ajouter "PAUSE=3"; ajouter "PHOTO=build/x-menu.ppm"            # Terminal, dans le dock : son nom
clic; ajouter "PAUSE=40"; ajouter "PHOTO=build/x-terminal.ppm"
clavier "touch delta"; ajouter "PAUSE=5"
ajouter "xterm -name essai.exe -geometry 44x13+300+200 -e sh -c 'cd /tmp/c; exec sh' > /dev/null 2>&1 &"
ajouter "PAUSE=40"; ajouter "PHOTO=build/x-wine.ppm"
clavier "touch vin"; ajouter "PAUSE=3"
ajouter "SUITE=sendkey ctrl-alt-l"; ajouter "PAUSE=5"; ajouter "PHOTO=build/x-linux.ppm"
clavier "touch retour"; ajouter "PAUSE=3"
ajouter "SUITE=sendkey ctrl-alt-l"; ajouter "PAUSE=5"; ajouter "PHOTO=build/x-wine2.ppm"
clavier "touch encore"; ajouter "PAUSE=3"
souris 380 748; clic; ajouter "PAUSE=3"; ajouter "PHOTO=build/x-menu-wine.ppm"  # le L du centre : une fenetre ouverte : (1024 - 322) / 2 + 10 + 19
souris 370 440; ajouter "PAUSE=18"; ajouter "PHOTO=build/x-vie-menu.ppm"         # Fichiers, dans le menu
ajouter "SUITE=sendkey esc"; ajouter "PAUSE=3"
souris 1023 300; ajouter "PAUSE=3"; suite=""                                # collee au bord
for i in 01 02 03 04 05 06 07 08 09 10 11 12; do suite="$suite|screendump build/x-bord-$i.ppm"; done; ajouter "SUITE=${suite#|}"
souris 965 312; ajouter "PAUSE=4"; ajouter "PHOTO=build/x-favoris.ppm"   # Fichiers, sans cacher son icone
ajouter "PAUSE=16"; ajouter "PHOTO=build/x-vie-ouvert.ppm"
souris 965 246; ajouter "PAUSE=18"; ajouter "PHOTO=build/x-vie-autre.ppm"         # Terminal
souris 980 748; clic; ajouter "PAUSE=5"; ajouter "PHOTO=build/x-horloge.ppm"     # un clic sur l'heure : l'horloge
clic; ajouter "PHOTO=build/x-refermee.ppm"
clic; ajouter "PAUSE=3"; souris 700 650; ajouter "PAUSE=3"                       # ouverte encore : le changement de cote la ferme
ajouter "SUITE=sendkey ctrl-alt-w"; ajouter "PAUSE=5"; ajouter "PHOTO=build/x-bouton.ppm"
ajouter "ls /tmp/c; [ -f /root/retour ] && echo retour=oui; echo fin des cotes"
PREMIERES=$ETAPES; ETAPES=""
souris 907 12;  clic; ajouter "PAUSE=5"                                         # A n'est plus agrandie
souris 873 107; clic; ajouter "PAUSE=2"                                         # le bouton d'arret, en haut a droite
souris 760 150; clic; ajouter "PAUSE=3"; ajouter "PHOTO=build/x-question.ppm"  # Eteindre
ajouter "echo encore=la"; clic; ajouter "PAUSE=25"                              # et on reclique
IFS='
'
# shellcheck disable=SC2086
set -- $PREMIERES "ls /tmp/a /tmp/b; echo fin de ls" "cat /tmp/bureau.err; echo fin des erreurs" "[ -f /root/delta ] && echo delta=oui" "date" \
   "grep -E 'Fatal|\(EE\) .*(fbdev|evdev|FBDEV)' /tmp/xorg.log ; echo fin du journal" PAUSE=3 $ETAPES
unset IFS
# Le journal de l'essai d'avant dit deja "LexCore est pret" : clavier-serie.sh taperait trop tot
rm -f build/test-x.txt
# shellcheck disable=SC2086
SORTIE=build/test-x.txt MONITEUR=$MONITEUR sh outils/clavier-serie.sh 400 \
   "sh -i" "export PATH=/bin:/usr/bin" "mkdir -p /tmp/a /tmp/b /tmp/c" \
   "/usr/lib/xorg/Xorg :0 -retro -logfile /tmp/xorg.log > /tmp/xorg.err 2>&1 &" PAUSE=60 \
   "export DISPLAY=:0 LEXOS_CALME=1 LEXOS_VIE=14000" "lexos-bureau > /tmp/bureau.err 2>&1 &" BUREAU PHOTO=build/x-nu.ppm \
   "SUITE=sendkey ctrl-alt-l" PAUSE=4 PHOTO=build/x-nu-wine.ppm "SUITE=sendkey ctrl-alt-l" PAUSE=3 \
   "xterm -geometry 44x13+100+80 -e sh -c 'cd /tmp/a; exec sh' > /dev/null 2>&1 &" \
   "xterm -geometry 44x13+560+80 -e sh -c 'cd /tmp/b; exec sh' > /dev/null 2>&1 &" PAUSE=90 PHOTO=build/x-depart.ppm \
   "$@" QEMU=quit | \
   timeout 1200 qemu-system-i386 -m 512 -cdrom build/lexcore.iso -boot d $DISQUE_AHCI -display none -serial stdio \
     -monitor tcp:127.0.0.1:"$MONITEUR",server,nowait > build/test-x.txt 2>&1
tr -d '\r' < build/test-x.txt > build/test-x-net.txt
grep -aq "LexCore est pret" build/test-x-net.txt || { echo "  [ECHEC] LexCore n'a pas demarre. La fin de build/test-x.txt :"; tail -n 5 build/test-x-net.txt; echo "ECHEC : le serveur X"; exit 1; }
echecs=0
verifier() {   # $1 motif attendu, $2 nom
    if grep -aqE "$1" build/test-x-net.txt; then echo "  [ok] $2"; else echo "  [ECHEC] $2"; echecs=$((echecs + 1)); fi
}
# ce que ls a repondu : /tmp/a: beta gamma, /tmp/b: quebec (et rien d'autre)
reponse=$(sed -n '/ls \/tmp\/a \/tmp\/b; echo fin de ls$/,/^fin de ls$/p' build/test-x-net.txt | grep -avE '^(/ # )?.*ls /tmp|^fin de ls|^$' | tr -s ' \n' ' ')
if [ "$reponse" = "/tmp/a: beta gamma /tmp/b: quebec " ]; then
    echo "  [ok] le clavier va a la fenetre cliquee, pas a celle sous le pointeur (quebec dans B, beta dans A, gamma dans A revenue)"
else
    echo "  [ECHEC] le clavier n'est pas alle a la bonne fenetre (ls : $reponse)"; echecs=$((echecs + 1))
fi
verifier "^delta=oui" "le Terminal lance par le dock a le clavier et marche (touch delta)"
if sed -n '/cat \/tmp\/bureau.err/,/^fin des erreurs/p' build/test-x-net.txt | grep -aqE "^(/usr/bin/)?lexos-"; then
    echo "  [ECHEC] le bureau s'est plaint (voir build/test-x.txt)"; echecs=$((echecs + 1))
else
    echo "  [ok] le bureau (fond, ecran, fenetres, barre, dock) n'a rien eu a redire"
fi
reponse=$(sed -n '/ls \/tmp\/c;.*fin des cotes$/,/^fin des cotes$/p' build/test-x-net.txt | grep -avE 'ls /tmp|^fin des|^$' | tr -s ' \n' ' ')
if [ "$reponse" = "encore vin retour=oui " ]; then
    echo "  [ok] Ctrl+Alt+L : le clavier suit d'un cote a l'autre (vin et encore cote Wine, retour cote Linux)"
else
    echo "  [ECHEC] Ctrl+Alt+L : le clavier n'a pas suivi ($reponse)"; echecs=$((echecs + 1))
fi
verifier "^16 52" "le terminal de A connait sa nouvelle taille (16 lignes de 52 lettres)"
verifier "^encore=la" "Eteindre ne part pas au premier clic (la machine tourne encore)"
verifier "^LexCore s'eteint" "Eteindre, reclique : les programmes finissent et LexCore s'eteint"
verifier "^fin du journal" "Xorg a tourne jusqu'au bout"
if sed -n '/grep -E .Fatal/,/^fin du journal/p' build/test-x-net.txt | grep -aqE "^\[ *[0-9.]+\] (\(EE\)|.*Fatal)"; then
    echo "  [ECHEC] Xorg : une erreur de fbdev, d'evdev ou une erreur fatale (voir build/test-x.txt)"; echecs=$((echecs + 1))
else
    echo "  [ok] Xorg : aucune erreur de l'ecran (fbdev) ni des entrees (evdev)"
fi
python3 outils/photo-x.py build/x-depart.ppm build/x-souris.ppm build/x-deplace.ppm build/x-texte.ppm \
    build/x-ferme.ppm build/x-agrandi.ppm build/x-reduit.ppm build/x-revenu.ppm \
    build/x-menu.ppm build/x-terminal.ppm build/x-tire.ppm build/x-question.ppm \
    build/x-wine.ppm build/x-linux.ppm build/x-wine2.ppm build/x-bouton.ppm build/x-nu.ppm build/x-nu-wine.ppm \
    build/x-menu-wine.ppm build/x-favoris.ppm build/x-horloge.ppm build/x-refermee.ppm \
    build/x-vie-menu.ppm build/x-vie-ouvert.ppm build/x-vie-autre.ppm build/x-bord-*.ppm || echecs=$((echecs + 1))
if [ $echecs -ne 0 ]; then echo "ECHEC : le serveur X ($echecs)"; exit 1; fi
echo "==> Le serveur X : tout est juste"
