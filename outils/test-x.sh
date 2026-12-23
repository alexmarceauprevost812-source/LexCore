#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - le serveur X : Xorg de Debian sur /dev/fb0, la souris (/dev/input/event0),
# le clavier (/dev/input/event1), le bureau de LexOS (lexos-fond, lexos-fenetres) et deux
# xterm sur des pseudo-terminaux (/dev/ptmx), l'un dans /tmp/a, l'autre dans /tmp/b.
#   1. Xorg, le fond, le gestionnaire et les xterm demarrent : photo (le degrade de
#      LexOS, deux fenetres avec leur barre de titre, une seule a le clavier) ;
#   2. la souris de QEMU va sur la barre de titre de A : photo (le pointeur a quitte
#      le centre) ;
#   3. elle tire cette barre de +60+40 : photo (la fenetre A a suivi) ;
#   4. clic dans B, pointeur pose sur A, le clavier de QEMU tape "touch quebec" : le
#      clavier est alle a B (cliquee), le texte y est dessine (photo) et c'est le
#      shell de B qui cree /tmp/b/quebec ;
#   5. clic dans A, pointeur pose sur B, "touch beta" : /tmp/a/beta ;
#   6. clic sur le bouton Fermer de B : photo (B est partie) ;
#   7. clic sur le bouton Agrandir de A : photo (A couvre l'ecran).
# Le disque est en -snapshot : rien n'est ecrit sur le vrai.
# Usage : outils/test-x.sh <disque> <port du moniteur QEMU>
DISQUE=$1
MONITEUR=${2:-45454}
DISQUE_AHCI="-drive file=$DISQUE,format=raw,if=none,id=disque,snapshot=on -device ahci,id=ahci -device ide-hd,drive=disque,bus=ahci.0"
echo "==> Le serveur X : Xorg, le bureau de LexOS, xterm, la souris et le clavier (build/test-x.txt)"
rm -f build/x-depart.ppm build/x-souris.ppm build/x-deplace.ppm build/x-texte.ppm build/x-ferme.ppm build/x-agrandi.ppm

ETAPES=""               # les commandes pour clavier-serie.sh, une par ligne
X=512; Y=384            # Xorg met le pointeur au centre de l'ecran (1024 x 768)
ajouter() { ETAPES="$ETAPES$1
"; }
souris() {   # aller en ($1, $2) par pas de 100 au plus : la file PS/2 de QEMU ne garde pas un grand saut
    dx=$(($1 - X)); dy=$(($2 - Y)); X=$1; Y=$2
    while [ $dx -ne 0 ] || [ $dy -ne 0 ]; do
        sx=$dx; [ $sx -gt 100 ] && sx=100; [ $sx -lt -100 ] && sx=-100
        sy=$dy; [ $sy -gt 100 ] && sy=100; [ $sy -lt -100 ] && sy=-100
        ajouter "QEMU=mouse_move $sx $sy"; dx=$((dx - sx)); dy=$((dy - sy))
    done
}
clavier() {  # une touche par lettre, puis Entree
    for t in $(echo "$1" | sed 's/./& /g; s/   / spc /g'); do ajouter "QEMU=sendkey $t"; done
    ajouter "QEMU=sendkey ret"
}
clic() { ajouter "QEMU=mouse_button 1"; ajouter "QEMU=mouse_button 0"; ajouter "PAUSE=3"; }
# le cadre d'une fenetre en +x+y commence en (x-1, y-24) : la barre de titre est au-dessus
souris 200 66;  ajouter "PAUSE=2"; ajouter "PHOTO=build/x-souris.ppm"         # sur la barre de titre de A
ajouter "QEMU=mouse_button 1"; souris 230 86; souris 260 106; ajouter "QEMU=mouse_button 0"
ajouter "PAUSE=5"; ajouter "PHOTO=build/x-deplace.ppm"                           # A est en +160+120
souris 700 200; clic                                                            # clic dans B
souris 300 250; ajouter "PAUSE=2"; clavier "touch quebec"                       # pointeur sur A
ajouter "PAUSE=10"; ajouter "PHOTO=build/x-texte.ppm"
clic                                                                            # clic dans A
souris 700 200; ajouter "PAUSE=2"; clavier "touch beta"; ajouter "PAUSE=8"     # pointeur sur B
souris 912 68;  clic; ajouter "PAUSE=5"; ajouter "PHOTO=build/x-ferme.ppm"     # Fermer de B
souris 491 108; clic; ajouter "PAUSE=8"; ajouter "PHOTO=build/x-agrandi.ppm"   # Agrandir de A
IFS='
'
# shellcheck disable=SC2086
set -- $ETAPES
unset IFS
# shellcheck disable=SC2086
SORTIE=build/test-x.txt MONITEUR=$MONITEUR sh outils/clavier-serie.sh 400 \
   "sh -i" "export PATH=/bin:/usr/bin" "mkdir -p /tmp/a /tmp/b" \
   "/usr/lib/xorg/Xorg :0 -retro -logfile /tmp/xorg.log > /tmp/xorg.err 2>&1 &" PAUSE=60 \
   "export DISPLAY=:0" "lexos-fond; echo fond=\$?" PAUSE=5 "lexos-fenetres > /tmp/fenetres.err 2>&1 &" PAUSE=10 \
   "xterm -geometry 60x15+100+80 -e sh -c 'cd /tmp/a; exec sh' > /dev/null 2>&1 &" \
   "xterm -geometry 60x15+560+80 -e sh -c 'cd /tmp/b; exec sh' > /dev/null 2>&1 &" PAUSE=90 PHOTO=build/x-depart.ppm \
   "$@" \
   "ls /tmp/a /tmp/b; echo fin de ls" "cat /tmp/fenetres.err; echo fin des erreurs" \
   "grep -E 'Fatal|\(EE\) .*(fbdev|evdev|FBDEV)' /tmp/xorg.log ; echo fin du journal" PAUSE=3 | \
   timeout 900 qemu-system-i386 -m 512 -cdrom build/lexcore.iso -boot d $DISQUE_AHCI -display none -serial stdio \
     -monitor tcp:127.0.0.1:"$MONITEUR",server,nowait > build/test-x.txt 2>&1
tr -d '\r' < build/test-x.txt > build/test-x-net.txt
echecs=0
verifier() {   # $1 motif attendu, $2 nom
    if grep -aqE "$1" build/test-x-net.txt; then echo "  [ok] $2"; else echo "  [ECHEC] $2"; echecs=$((echecs + 1)); fi
}
# ce que ls a repondu : /tmp/a: beta, /tmp/b: quebec (et rien d'autre)
reponse=$(sed -n '/ls \/tmp\/a \/tmp\/b; echo fin de ls$/,/^fin de ls$/p' build/test-x-net.txt | grep -avE '^(/ # )?.*ls /tmp|^fin de ls|^$' | tr '\n' ' ')
if [ "$reponse" = "/tmp/a: beta /tmp/b: quebec " ]; then
    echo "  [ok] le clavier va a la fenetre cliquee, pas a celle sous le pointeur (quebec dans B, beta dans A)"
else
    echo "  [ECHEC] le clavier n'est pas alle a la bonne fenetre (ls : $reponse)"; echecs=$((echecs + 1))
fi
verifier "^fond=0" "lexos-fond a pose le fond d'ecran"
if sed -n '/cat \/tmp\/fenetres.err/,/^fin des erreurs/p' build/test-x-net.txt | grep -aq "lexos-fenetres"; then
    echo "  [ECHEC] lexos-fenetres s'est plaint (voir build/test-x.txt)"; echecs=$((echecs + 1))
else
    echo "  [ok] lexos-fenetres n'a rien eu a redire"
fi
verifier "^fin du journal" "Xorg a tourne jusqu'au bout"
if sed -n '/grep -E .Fatal/,/^fin du journal/p' build/test-x-net.txt | grep -aqE "^\[ *[0-9.]+\] (\(EE\)|.*Fatal)"; then
    echo "  [ECHEC] Xorg : une erreur de fbdev, d'evdev ou une erreur fatale (voir build/test-x.txt)"; echecs=$((echecs + 1))
else
    echo "  [ok] Xorg : aucune erreur de l'ecran (fbdev) ni des entrees (evdev)"
fi
python3 outils/photo-x.py build/x-depart.ppm build/x-souris.ppm build/x-deplace.ppm build/x-texte.ppm \
    build/x-ferme.ppm build/x-agrandi.ppm || echecs=$((echecs + 1))
if [ $echecs -ne 0 ]; then echo "ECHEC : le serveur X ($echecs)"; exit 1; fi
echo "==> Le serveur X : tout est juste"
