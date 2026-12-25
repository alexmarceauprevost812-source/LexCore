#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - Fichiers, du cote Linux (lexos-fichiers), apres test-terminal.sh, dans une machine a lui :
#   1. « fic » dans la barre Chercher du bureau : Fichiers s'ouvre dans la maison ; photo ;
#   2. Suppr sur notes.txt : une question (photo) ; Entree : il est a la corbeille, avec sa fiche ;
#   3. Ctrl+N : un dossier neuf ; Ctrl+C puis Ctrl+V au meme endroit : « photo (2).png » ; F2 : un nouveau nom ;
#   4. la vue en icones : photo ; Suppr sur la copie ; Fermer : plus de fenetre ;
#   5. « lexos-fichiers --corbeille » : photo ; Restaurer remet notes.txt a sa place ;
#   6. Vider la corbeille : Entree repond Annuler (rien n'est efface) ; le bouton Vider efface pour de bon.
# Le disque est en -snapshot : rien n'est ecrit sur le vrai.
# Usage : outils/test-fichiers.sh <disque> <port du moniteur QEMU> [<iso>]
DISQUE=$1
MONITEUR=${2:-15456}
ISO=${3:-build/lexcore.iso}
S=${SORTIE_FICHIERS:-build/fichiers}    # le debut du nom des photos et du journal
echo "==> Fichiers : la corbeille, copier, renommer, les deux vues ($S.txt, $S-*.ppm)"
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
C=/root/.local/share/Trash
ajouter "cd /root; echo un > notes.txt; echo deux > photo.png; echo trois > zebre.mp3; cd /"
souris 300 700; clic; touches f i c; touches ret; ajouter "PAUSE=15"
lire ouvert "lexos-titres"
photo liste
touches n; touches delete; photo question; touches ret
lire jete "ls /root; echo --; ls $C/files; cat $C/info/notes.txt.trashinfo"
touches ctrl-n; touches n e u f; touches ret
touches p; touches ctrl-c; touches ctrl-v; ajouter "PAUSE=4"
touches z; touches f2; touches backspace backspace backspace backspace backspace backspace backspace backspace backspace
touches z o u l o u; touches ret
lire milieu "ls /root; cat '/root/photo (2).png'"
souris 878 221; clic; photo icones                               # Vue icones
touches p; touches delete; touches ret
souris 931 128; clic; ajouter "PAUSE=5"                          # Fermer
lire ferme "lexos-titres"
ajouter "lexos-fichiers --corbeille > /dev/null 2>&1 &"; ajouter "PAUSE=10"
photo corbeille
souris 270 348; clic; souris 122 717; clic                       # notes.txt, puis Restaurer (la 2e fenetre : a gauche comme la 1re, 24 points plus bas)
lire restaure "ls /root; echo --; ls $C/files $C/info"
souris 330 717; clic; photo vider; touches ret                   # Vider la corbeille : Entree, c'est Annuler
lire annule "ls $C/files"
souris 330 717; clic; souris 660 508; clic  ; ajouter "PAUSE=4"
lire vide "ls $C/files $C/info; echo corbeille-lue"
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
ligne() { entre "$1" | tr -s '\n' ' '; }
entre ouvert | grep -qE '^0 64 140 880 600 \* Fichiers$'; dire $? "« fic » dans Chercher ouvre Fichiers, avec le clavier ($(ligne ouvert))"
j=$(ligne jete)
echo "$j" | grep -q "photo.png zebre.mp3 -- notes.txt " && ! echo "${j%%--*}" | grep -q "notes.txt" && echo "$j" | grep -q "Path=/root/notes.txt" && echo "$j" | grep -q "DeletionDate=20"
dire $? "Suppr puis Entree : notes.txt est a la corbeille, avec sa fiche ($j)"
m=$(ligne milieu)
echo "$m" | grep -q " neuf " ; dire $? "Ctrl+N : le dossier « neuf » est cree"
echo "$m" | grep -q "photo (2).png" && echo "$m" | grep -q "photo.png" && echo "$m" | grep -q " deux $"; dire $? "Ctrl+C, Ctrl+V au meme endroit : « photo (2).png », avec le meme contenu"
echo "$m" | grep -q " zoulou" && ! echo "$m" | grep -q "zebre"; dire $? "F2 : zebre.mp3 devient zoulou ($m)"
[ -z "$(entre ferme)" ]; dire $? "Fermer : plus de fenetre ($(ligne ferme))"
r=$(ligne restaure)
echo "${r%%--*}" | grep -q "notes.txt" && ! echo "${r#*--}" | grep -q "notes" && echo "${r#*--}" | grep -q "photo (2).png.trashinfo"
dire $? "Restaurer : notes.txt est revenu a sa place, « photo (2).png » reste a la corbeille ($r)"
ligne annule | grep -q "photo (2).png"; dire $? "Vider la corbeille, puis Entree : c'est Annuler, rien n'est efface ($(ligne annule))"
v=$(ligne vide)
echo "$v" | grep -q "corbeille-lue" && ! echo "$v" | grep -q "photo"; dire $? "le bouton Vider : la corbeille est vide ($v)"
sed -n '/cat \/tmp\/bureau.err/,/^fin des erreurs/p' "$S-net.txt" | grep -aq "^lexos-"; [ $? -ne 0 ]; dire $? "le bureau n'a rien eu a redire"
python3 outils/photo-fichiers.py "$S" || echecs=$((echecs + 1))
if [ $echecs -ne 0 ]; then echo "ECHEC : Fichiers ($echecs)"; exit 1; fi
echo "==> Fichiers : tout est juste"
