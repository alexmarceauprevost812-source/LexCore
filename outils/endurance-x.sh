#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - les gros essais d'endurance (make test-endurance-x) : LexCore sous une
# charge graphique, avec des allers-retours par le Portail.
# Usage : outils/endurance-x.sh <iso> <racine du disque> <dossier de Wine prepare> <minutes> <journal>
#  1. Un disque neuf, fait comme pour test-wine (la racine du jour plus le dossier de
#     Wine prepare). LexCore demarre par GRUB (ecran graphique).
#  2. La charge : Xorg et le bureau de LexOS (fond, fenetres, barre), puis ico (un polyedre qui
#     tourne sans arret), xclock (une aiguille par seconde), xeyes, deux xterm qui
#     travaillent sans arret, et le Bloc-notes de Wine.
#  3. Pendant <minutes> minutes, tour apres tour : bonjour.exe par le Portail (et
#     cmd.exe un tour sur cinq), puis MemFree (/proc/meminfo) et une photo de l'ecran.
#     A chaque retour, une photo du cote Linux, Ctrl+Alt+L, une photo du cote Wine, et
#     Ctrl+Alt+L encore. outils/photo-endurance-x.py verifie que l'ecran n'est pas noir,
#     qu'il bouge (ico et xclock ont change depuis la photo d'avant) et que le
#     Bloc-notes est toujours la, de son cote, sans ico ni xclock.
#  4. A la fin : aucun plantage, la memoire libre ne baisse plus sur la deuxieme
#     moitie des tours (une fuite la ferait baisser a chaque tour), et e2fsck.
set -u
ISO=$1
RACINE=$2
PREFIXE=$3
MINUTES=$4
JOURNAL=$5
OUTILS=$(dirname "$0")
MONITEUR=${MONITEUR_X:-15462}
PHOTOS=$PWD/build/endurance-x
if [ ! -f "$PREFIXE/.pret-wine" ]; then
    echo "ECHEC : le dossier de Wine n'est pas prepare ($PREFIXE) : make test-wine le prepare"; exit 1
fi
TRAVAIL=$(mktemp -d -p "$(dirname "$RACINE")")    # pas dans /tmp : il est souvent trop petit
trap 'kill $QEMU_PID 2>/dev/null; rm -rf "$TRAVAIL"' EXIT
QEMU_PID=0
cp -a "$RACINE" "$TRAVAIL/racine"
rm -rf "$TRAVAIL/racine/home/wine/.wine" && cp -a "$PREFIXE/.wine" "$TRAVAIL/racine/home/wine/.wine"
sh "$OUTILS/disque.sh" "$TRAVAIL/racine" "$TRAVAIL/essai.img"
rm -rf "$TRAVAIL/racine" "$PHOTOS" && mkdir -p "$PHOTOS"

echo "==> Gros essai d'endurance : charge graphique et Portail, $MINUTES minute(s) ($JOURNAL)"
mkfifo "$TRAVAIL/clavier"
qemu-system-i386 -m 768 -cdrom "$ISO" -boot d \
    -drive file="$TRAVAIL/essai.img",format=raw,if=none,id=disque -device ahci,id=ahci -device ide-hd,drive=disque,bus=ahci.0 \
    -display none -serial stdio -monitor tcp:127.0.0.1:"$MONITEUR",server,nowait \
    < "$TRAVAIL/clavier" > "$TRAVAIL/sortie.txt" 2>&1 &
QEMU_PID=$!
exec 3> "$TRAVAIL/clavier"

taper() { printf '%s\r' "$1" >&3; sleep 1.5; }
attendre() {   # $1 = motif (grep -E), $2 = secondes au plus
    t=0
    until tr -d '\r' < "$TRAVAIL/sortie.txt" | grep -aqE "$1"; do
        sleep 2; t=$((t + 2))
        if [ $t -ge "$2" ]; then echo "  [ECHEC] rien vu de \"$1\" apres $2 s"; return 1; fi
    done
}
photo() { rm -f "$1"; printf 'screendump %s\n' "$1" | nc -q 2 127.0.0.1 "$MONITEUR" > /dev/null; sleep 1; }
autre_cote() { printf 'sendkey ctrl-alt-l\n' | nc -q 1 127.0.0.1 "$MONITEUR" > /dev/null; sleep 3; }
finir() {
    exec 3>&-
    kill $QEMU_PID 2>/dev/null; wait $QEMU_PID 2>/dev/null
    tr -d '\r' < "$TRAVAIL/sortie.txt" > "$JOURNAL"
}

echecs=0
if ! attendre 'LexCore est pret' 300; then finir; exit 1; fi
taper "sh -i"
taper "export PATH=/bin:/usr/bin"
taper "/usr/lib/xorg/Xorg :0 -retro -logfile /tmp/xorg.log > /tmp/xorg.err 2>&1 & XORG=\$!"
sleep 60
taper "export DISPLAY=:0 WINEDEBUG=-all LEXOS_VEILLE=0"
taper "lexos-bureau > /tmp/bureau.err 2>&1 & PIDS=\"\$PIDS \$!\""
sh "$OUTILS/bureau-pret.sh" "$MONITEUR" || { finir; exit 1; }
# Le Bloc-notes d'abord, la charge ensuite : Wine n'attend son explorateur que 10 secondes
# (win32u), et sous TCG, avec toute la charge deja la, il les depasse et abandonne.
taper "/opt/wine/lib/wine/i386-windows/notepad.exe > /tmp/notepad.err 2>&1 & PIDS=\"\$PIDS \$!\""
t=0                                     # le Bloc-notes vient apres le demarrage de Wine sous TCG
until photo "$PHOTOS/depart.ppm"; python3 "$OUTILS/photo-blocnotes.py" fenetre "$PHOTOS/depart.ppm"; do
    sleep 15; t=$((t + 15))
    if [ $t -ge 1200 ]; then echo "  [ECHEC] la fenetre du Bloc-notes n'est pas venue"; finir; exit 1; fi
done
taper "ico -geometry 190x250+745+10 > /dev/null 2>&1 & PIDS=\"\$PIDS \$!\""
taper "xclock -update 1 -geometry 130x130+745+305 > /dev/null 2>&1 & PIDS=\"\$PIDS \$!\""
taper "xeyes -geometry 50x100+882+305 > /dev/null 2>&1 & PIDS=\"\$PIDS \$!\""
taper "xterm -geometry 80x9+10+572 -e sh -c 'while :; do ls -R /usr/share/X11; done' > /dev/null 2>&1 & PIDS=\"\$PIDS \$!\""
taper "xterm -geometry 22x9+745+572 -e sh -c 'while :; do cat /proc/meminfo; sleep 1; done' > /dev/null 2>&1 & PIDS=\"\$PIDS \$!\""
sleep 60; photo "$PHOTOS/depart.ppm"
echo "  [ok] la charge est en place : Xorg, le bureau de LexOS, ico, xclock, xeyes, deux xterm et le Bloc-notes"
cp "$PHOTOS/depart.ppm" "$PHOTOS/avant.ppm"

fin=$(( $(date +%s) + MINUTES * 60 ))
tour=0
while [ "$(date +%s)" -lt $fin ]; do
    tour=$((tour + 1))
    taper "bonjour.exe tour $tour; echo retour-$tour=\$?"
    attendre "^retour-$tour=[0-9]" 900 || { echecs=$((echecs + 1)); break; }
    if [ $((tour % 5)) -eq 1 ]; then
        taper "/opt/wine/lib/wine/i386-windows/cmd.exe /c set /a $tour*7; echo; echo cmd-$tour=\$?"
        attendre "^cmd-$tour=[0-9]" 900 || { echecs=$((echecs + 1)); break; }
    fi
    taper "grep MemFree /proc/meminfo; echo memoire-$tour"
    attendre "^memoire-$tour" 120 || { echecs=$((echecs + 1)); break; }
    photo "$PHOTOS/apres.ppm"
    autre_cote; photo "$PHOTOS/wine.ppm"; autre_cote
    if python3 "$OUTILS/photo-endurance-x.py" "$PHOTOS/avant.ppm" "$PHOTOS/apres.ppm" "$PHOTOS/wine.ppm" > "$TRAVAIL/photo.txt"; then
        echo "Tour $tour : $(tr -d '\r' < "$TRAVAIL/sortie.txt" | grep -aE "^MemFree" | tail -1 | tr -s ' '), ecran juste"
    else
        echo "Tour $tour : ECHEC de la photo"; sed 's/^/    /' "$TRAVAIL/photo.txt"
        cp "$PHOTOS/apres.ppm" "$PHOTOS/echec-$tour.ppm"; cp "$PHOTOS/wine.ppm" "$PHOTOS/echec-$tour-wine.ppm"
        echecs=$((echecs + 1))
    fi
    mv "$PHOTOS/apres.ppm" "$PHOTOS/avant.ppm"
done
# Fin propre, comme on eteint une machine : les applications, puis Wine (wineserver
# s'arrete seul quand plus personne ne l'utilise), puis Xorg, puis sync.
taper "kill \$PIDS; sleep 20; kill \$XORG; sleep 10; sync; echo fini-endurance"
attendre '^fini-endurance' 300 || echecs=$((echecs + 1))
sleep 5
finir

# Le Portail : chaque bonjour.exe et cmd.exe est revenu avec le code 0
retours=$(grep -acE '^retour-[0-9]+=0$' "$JOURNAL")
cmds=$(grep -acE '^cmd-[0-9]+=0$' "$JOURNAL")
if [ "$tour" -ge 1 ] && [ "$retours" -eq "$tour" ]; then
    echo "  [ok] $tour allers-retours par le Portail sous la charge (bonjour.exe ; $cmds fois cmd.exe), tous avec le code 0"
else
    echo "  [ECHEC] allers-retours par le Portail : $retours sur $tour avec le code 0"; echecs=$((echecs + 1))
fi
# La memoire : au debut, la memoire libre baisse un peu (les xterm remplissent leur
# historique, Wine prend ses aises), puis elle ne bouge plus. Une fuite, elle, la fait
# baisser a chaque tour. Les xterm lancent sans arret de petits programmes : selon l'instant,
# il y en a un de plus ou de moins (2492 Ko, mesures). On compare donc le plus bas de chaque
# moitie des tours : la deuxieme ne doit pas descendre de plus de ECART_MEMOIRE Ko (1 Mo) sous la premiere.
grep -aE '^MemFree' "$JOURNAL" | awk '{print $2}' > "$TRAVAIL/memoire.txt"
n=$(wc -l < "$TRAVAIL/memoire.txt")
if [ "$n" -ge 4 ]; then
    milieu=$(( (n + 1) / 2 ))
    debut=$(head -n "$milieu" "$TRAVAIL/memoire.txt" | sort -n | head -1)
    finale=$(tail -n +$((milieu + 1)) "$TRAVAIL/memoire.txt" | sort -n | head -1)
    if [ $((debut - finale)) -le "${ECART_MEMOIRE:-1024}" ]; then
        echo "  [ok] la memoire libre ne baisse plus : au plus bas $debut Ko jusqu'au tour $milieu, $finale Ko ensuite ($n tours)"
    else
        echo "  [ECHEC] la memoire libre baisse encore : au plus bas $debut Ko jusqu'au tour $milieu, $finale Ko ensuite ($n tours)"; echecs=$((echecs + 1))
    fi
else
    echo "  [ECHEC] trop peu de tours pour juger la memoire ($n)"; echecs=$((echecs + 1))
fi
if sed -n '/sh -i/,$p' "$JOURNAL" | grep -aqE 'Programme arrete|PANIQUE'; then
    echo "  [ECHEC] un programme ou le noyau a plante :"
    sed -n '/sh -i/,$p' "$JOURNAL" | grep -aE -A1 'Programme arrete|PANIQUE' | head -8
    echecs=$((echecs + 1))
else
    echo "  [ok] aucun plantage (ni Xorg, ni les applications, ni Wine, ni le noyau)"
fi
if e2fsck -fn "$TRAVAIL/essai.img" > "$TRAVAIL/fsck.txt" 2>&1; then
    echo "  [ok] e2fsck : le disque est propre apres l'essai"
else
    echo "  [ECHEC] e2fsck :"; grep -v '^$' "$TRAVAIL/fsck.txt" | head -30; echecs=$((echecs + 1))
fi
if [ $echecs -eq 0 ]; then echo "==> Gros essai d'endurance : tout est juste ($tour tours)"; exit 0; fi
echo "==> Gros essai d'endurance : $echecs echec(s)"; exit 1
