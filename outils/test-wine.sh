#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - essai lent du chemin Wine (make test-wine), a rouler avant chaque version.
# Usage : outils/test-wine.sh <noyau> <disque propre> <dossier du prefixe garde> <racine du disque>
#  1. Une seule fois (ou quand Wine change) : "wine wineboot -i" sur une copie du
#     disque, c'est long (10 a 20 minutes sous QEMU). On garde seulement le
#     dossier /root/.wine qu'il a cree (debugfs rdump).
#  2. A chaque essai : un disque neuf, fait de la racine du jour (les derniers
#     programmes) plus ce dossier. bonjour.exe tape directement (le Portail le
#     confie a Wine), puis "wine cmd /c echo". On verifie les reponses, l'absence
#     de plantage, puis le disque avec e2fsck.
#  3. Le Bloc-notes sous X : sur ce disque (en -snapshot), Xorg et le bureau de LexOS
#     (lexos-bureau) demarrent,
#     puis notepad.exe par le Portail et Wine (winex11). On attend sa fenetre (photos de
#     l'ecran par le moniteur de QEMU), le clavier de QEMU y tape "bonjour quebec",
#     et une photo montre le texte dessine (outils/photo-blocnotes.py).
# Les commandes sont envoyees au port serie quand LexCore a fini la precedente
# (on attend une marque dans ce qu'il affiche), pas apres un delai fixe.
set -u
NOYAU=$1
PROPRE=$2
PREFIXE=$3
RACINE=$4
WINESERVER=$RACINE/opt/wine/bin/wineserver
TRAVAIL=$(mktemp -d -p "$(dirname "$RACINE")")   # pas dans /tmp : il est souvent trop petit pour 2 Go
JOURNAL=$(dirname "$RACINE")/test-wine.txt          # ce que LexCore a affiche, garde pour comprendre un echec
trap 'kill $QEMU_PID 2>/dev/null; [ -n "${SORTIE:-}" ] && cp "$SORTIE" "$JOURNAL"; rm -rf "$TRAVAIL"' EXIT
QEMU_PID=0

DEMARRAGE="-m 256 -kernel $NOYAU"       # la partie 3 demarre par GRUB (ecran graphique)
demarrer() {   # $1 = disque (et ses options), $2 = fichier de sortie
    mkfifo "$TRAVAIL/clavier"
    # shellcheck disable=SC2086
    qemu-system-i386 $DEMARRAGE -drive file="$1",format=raw,if=none,id=disque \
        -device ahci,id=ahci -device ide-hd,drive=disque,bus=ahci.0 \
        -display none -serial stdio < "$TRAVAIL/clavier" > "$2" 2>&1 &
    QEMU_PID=$!
    exec 3> "$TRAVAIL/clavier"
    SORTIE=$2
}

arreter() {
    exec 3>&-
    kill $QEMU_PID 2>/dev/null
    wait $QEMU_PID 2>/dev/null
    rm -f "$TRAVAIL/clavier"
}

taper() { printf '%s\r' "$1" >&3; sleep 1; }

attendre() {   # $1 = motif (grep -E), $2 = secondes au plus
    t=0
    until tr -d '\r' < "$SORTIE" | grep -aqE "$1"; do
        sleep 2; t=$((t + 2))
        if [ $t -ge "$2" ]; then echo "  [ECHEC] rien vu de \"$1\" apres $2 s (journal : $JOURNAL)"; return 1; fi
    done
}

# ---- 1. Dossier de Wine prepare (garde tant que Wine ne change pas) ----
if [ ! -f "$WINESERVER" ]; then echo "  [ECHEC] Wine n'est pas installe ($WINESERVER)"; exit 1; fi
if [ ! -f "$PREFIXE/.pret-wine" ] || [ "$WINESERVER" -nt "$PREFIXE/.pret-wine" ]; then
    echo "==> Preparation du dossier de Wine (wineboot -i) : 10 a 20 minutes sous QEMU"
    cp --sparse=always "$PROPRE" "$TRAVAIL/boot.img"
    demarrer "$TRAVAIL/boot.img" "$TRAVAIL/boot.txt"
    attendre 'lexcore.*>' 300 || exit 1
    taper "sh -i"
    taper "export WINEDEBUG=-all"
    # Par le Portail : root lance un .exe, Wine tourne sous l'utilisateur wine (/home/wine/.wine)
    taper "/opt/wine/lib/wine/i386-windows/wineboot.exe -i; echo code-boot=\$?"
    attendre 'code-boot=[0-9]' 1800 || exit 1
    taper "sleep 8; sync; echo fini-boot"      # wineserver s'arrete seul quand plus personne ne l'utilise
    attendre '^fini-boot' 120 || exit 1
    sleep 3
    arreter
    rm -rf "$PREFIXE" "$PREFIXE.tmp" && mkdir -p "$PREFIXE.tmp"
    debugfs -R "rdump /home/wine/.wine $PREFIXE.tmp" "$TRAVAIL/boot.img" > /dev/null 2>&1
    if [ ! -f "$PREFIXE.tmp/.wine/system.reg" ]; then
        echo "  [ECHEC] wineboot n'a pas cree /home/wine/.wine/system.reg"; exit 1
    fi
    rm -f "$TRAVAIL/boot.img"
    touch "$PREFIXE.tmp/.pret-wine" && mv "$PREFIXE.tmp" "$PREFIXE"
    echo "  [ok] dossier de Wine pret ($PREFIXE)"
fi

# ---- Disque neuf : la racine du jour + le dossier de Wine ----
cp -a "$RACINE" "$TRAVAIL/racine"
rm -rf "$TRAVAIL/racine/home/wine/.wine" && cp -a "$PREFIXE/.wine" "$TRAVAIL/racine/home/wine/.wine"
sh "$(dirname "$0")/disque.sh" "$TRAVAIL/racine" "$TRAVAIL/essai.img"   # /home/wine a l'utilisateur wine
rm -rf "$TRAVAIL/racine"

# ---- 2. Les .exe par Wine ----
echo "==> bonjour.exe par le Portail et Wine, puis cmd.exe (quelques minutes)"
demarrer "$TRAVAIL/essai.img" "$TRAVAIL/essai.txt"
attendre 'lexcore.*>' 300 || exit 1
taper "sh -i"
taper "export WINEDEBUG=-all"
taper "bonjour.exe un deux; echo code-portail=\$?"
attendre 'code-portail=[0-9]' 900
taper "/opt/wine/lib/wine/i386-windows/cmd.exe /c set /a 6*7; echo; echo code-cmd=\$?"   # 42 : absent de la commande tapee
attendre 'code-cmd=[0-9]' 900
# L'enclos : bienvenue.txt est lisible par tous, mais hors des dossiers permis a Wine
taper "/opt/wine/lib/wine/i386-windows/cmd.exe /c 'if exist Z:\\bienvenue.txt (echo bienvenue-VUE) else (echo bienvenue-CACHEE)'; echo code-enclos=\$?"
attendre 'code-enclos=[0-9]' 600
taper "sleep 8; sync; echo fini-wine"      # wineserver s'arrete seul
attendre '^fini-wine' 120
sleep 10                       # le temps qu'un plantage a la fermeture se montre
arreter

echecs=0
verifier() {   # $1 = motif attendu dans la sortie, $2 = description
    if tr -d '\r' < "$TRAVAIL/essai.txt" | grep -aqE "$1"; then echo "  [ok] $2"
    else echo "  [ECHEC] $2"; echecs=$((echecs + 1)); fi
}
verifier 'Bonjour de Windows sur LexCore' "bonjour.exe tape directement : le Portail le confie a Wine"
verifier '"Z:\\bin\\bonjour.exe" un deux' "Wine lui passe ses arguments"
verifier 'code-portail=0' "bonjour.exe se termine avec le code 0"
verifier '^(.*[^0-9*])?42([^0-9].*)?$' "wine cmd /c set /a 6*7 repond 42"
verifier 'code-cmd=0' "cmd.exe se termine avec le code 0"
# La reponse de cmd.exe, seule sur sa ligne : sans les codes d'ecran (ESC[?25l...), et
# pas la commande tapee, que la console coupe a 80 colonnes ("bienvenue-VUE) else...")
reponse=$(tr -d '\r' < "$TRAVAIL/essai.txt" | sed 's/\x1b\[[0-9;?]*[a-zA-Z]//g' | grep -aE '^bienvenue-(VUE|CACHEE)$')
if [ "$reponse" = "bienvenue-CACHEE" ]; then
    echo "  [ok] l'enclos : Wine ne voit pas bienvenue.txt par Z: (hors des dossiers permis)"
else
    echo "  [ECHEC] l'enclos : cmd.exe a repondu \"$reponse\" pour bienvenue.txt par Z:"; echecs=$((echecs + 1))
fi
# wineserver range ses prises dans /tmp/.wine-<uid> : celui de l'utilisateur wine, jamais celui de root
tmp=$(debugfs -R "ls /tmp" "$TRAVAIL/essai.img" 2>/dev/null)
if echo "$tmp" | grep -q '\.wine-1000' && ! echo "$tmp" | grep -q '\.wine-0\b'; then
    echo "  [ok] Wine a tourne sous l'utilisateur wine (uid 1000), pas en root"
else echo "  [ECHEC] Wine n'a pas tourne sous l'utilisateur wine (/tmp : $(echo $tmp))"; echecs=$((echecs + 1)); fi
proprio=$(debugfs -R "stat /home/wine/.wine/system.reg" "$TRAVAIL/essai.img" 2>/dev/null | grep -o 'User: *[0-9]*')
if [ "$proprio" = "User:  1000" ] || [ "$proprio" = "User: 1000" ]; then echo "  [ok] /home/wine/.wine appartient a wine"
else echo "  [ECHEC] /home/wine/.wine/system.reg : $proprio"; echecs=$((echecs + 1)); fi
# seulement apres "sh -i" : avant, les essais du demarrage plantent un programme expres (crash)
apres_shell() { tr -d '\r' < "$TRAVAIL/essai.txt" | sed -n '/sh -i/,$p'; }
if apres_shell | grep -aqE 'Programme arrete|PANIQUE'; then
    echo "  [ECHEC] un programme ou le noyau a plante :"
    apres_shell | grep -aE -A1 'Programme arrete|PANIQUE' | head -8
    echecs=$((echecs + 1))
else
    echo "  [ok] aucun plantage (ni Wine, ni services.exe, ni le noyau)"
fi
if e2fsck -fn "$TRAVAIL/essai.img" > "$TRAVAIL/fsck.txt" 2>&1; then
    echo "  [ok] e2fsck : le disque est propre apres Wine"
else
    echo "  [ECHEC] e2fsck :"; tail -5 "$TRAVAIL/fsck.txt"; echecs=$((echecs + 1))
fi

# ---- 3. Le Bloc-notes de Wine sous X ----
echo "==> Le Bloc-notes de Wine sous X (quelques minutes, photos dans build/)"
MONITEUR=${MONITEUR_WINE:-15460}
DEMARRAGE="-m 512 -cdrom $(dirname "$NOYAU")/lexcore.iso -boot d -monitor tcp:127.0.0.1:$MONITEUR,server,nowait"
AVANT=$PWD/build/blocnotes-avant.ppm
APRES=$PWD/build/blocnotes-apres.ppm
moniteur() { printf '%s\n' "$1" | nc -q 1 127.0.0.1 "$MONITEUR" > /dev/null; }
photo() { rm -f "$1"; printf 'screendump %s\n' "$1" | nc -q 2 127.0.0.1 "$MONITEUR" > /dev/null; sleep 1; }
REDUIT=$PWD/build/blocnotes-reduit.ppm
REVENU=$PWD/build/blocnotes-revenu.ppm
TIRE=$PWD/build/blocnotes-tire.ppm
COTE_LINUX=$PWD/build/blocnotes-cote-linux.ppm
COTE_WINE=$PWD/build/blocnotes-cote-wine.ppm
# Le menu du cote Wine (lexos-menu) : le L, qui recule a gauche a chaque fenetre de plus, puis la
# place de l'application dans le menu (bureau/menu.conf, 5 par ligne)
PROGRAMMES="winemine:380:712:425 wordpad:271:612:425 winefile:175:412:425 winecfg:175:512:517"
X=512; Y=384                                # Xorg met le pointeur au centre
souris() {                                  # aller en ($1, $2), par pas de 100 au plus
    while [ $X -ne "$1" ] || [ $Y -ne "$2" ]; do
        sx=$(($1 - X)); [ $sx -gt 100 ] && sx=100; [ $sx -lt -100 ] && sx=-100
        sy=$(($2 - Y)); [ $sy -gt 100 ] && sy=100; [ $sy -lt -100 ] && sy=-100
        moniteur "mouse_move $sx $sy"; X=$((X + sx)); Y=$((Y + sy))
    done
}
clic() { moniteur "mouse_button 1"; moniteur "mouse_button 0"; }
rm -f "$AVANT" "$APRES" "$REDUIT" "$REVENU" "$TIRE" "$COTE_LINUX" "$COTE_WINE" "$PWD"/build/wine-*.ppm
demarrer "$TRAVAIL/essai.img,snapshot=on" "$TRAVAIL/x.txt"
if attendre 'LexCore est pret' 300; then
    taper "sh -i"
    taper "export PATH=/bin:/usr/bin"
    taper "/usr/lib/xorg/Xorg :0 -retro -logfile /tmp/xorg.log > /tmp/xorg.err 2>&1 &"
    sleep 60
    taper "export DISPLAY=:0 WINEDEBUG=-all LEXOS_VEILLE=0"
    taper "lexos-bureau > /tmp/bureau.err 2>&1 &"
    sh "$(dirname "$0")/bureau-pret.sh" "$MONITEUR" || echecs=$((echecs + 1))
    moniteur "sendkey ctrl-alt-l"; sleep 5      # du cote Wine : les favoris sortent quand la souris approche
    souris 1016 364; sleep 2; souris 981 364; sleep 2; clic      # Bloc-notes, le 3e : le .exe part par le Portail
    souris 700 650
    t=0                                     # la fenetre vient apres le demarrage de Wine sous TCG
    until photo "$AVANT"; python3 "$(dirname "$0")/photo-blocnotes.py" fenetre "$AVANT"; do
        sleep 15; t=$((t + 15)); [ $t -ge 1200 ] && break
    done
    sleep 10; photo "$AVANT"                # le curseur de texte est pose
    for t in b o n j o u r spc q u e b e c; do moniteur "sendkey $t"; sleep 0.5; done
    sleep 20; photo "$APRES"
    # Reduire, revenir par la barre des taches, taper encore, puis tirer le coin
    if CADRE=$(python3 "$(dirname "$0")/photo-blocnotes.py" cadre "$APRES"); then
        # shellcheck disable=SC2086
        set -- $CADRE                       # gauche haut droite bas
        souris $(($3 + 1 - 4 - 3 - 9 - 42)) $(($2 + 12)); clic; sleep 10; photo "$REDUIT"
        souris 567 752; clic; sleep 15
        for t in spc o k o k; do moniteur "sendkey $t"; sleep 0.5; done
        sleep 10; photo "$REVENU"
        souris $(($3 - 1)) $(($4 - 1)); moniteur "mouse_button 1"
        souris $(($3 - 61)) $(($4 - 41)); souris $(($3 - 121)) $(($4 - 81)); moniteur "mouse_button 0"
        sleep 20; photo "$TIRE"
        # Ctrl+Alt+L : le cote Linux, puis le cote Wine, et on tape encore dans le Bloc-notes
        moniteur "sendkey ctrl-alt-l"; sleep 5; photo "$COTE_LINUX"
        moniteur "sendkey ctrl-alt-l"; sleep 5
        for t in spc l a; do moniteur "sendkey $t"; sleep 0.5; done
        sleep 10; photo "$COTE_WINE"
    fi
    # Les autres programmes de Wine, un par un, par le menu : une photo de chacun
    PRECEDENTE=$PWD/build/wine-0.ppm; photo "$PRECEDENTE"
    for p in $PROGRAMMES; do
        IFS=: read -r _ l x y <<FIN
$p
FIN
        souris "$l" 748; clic; sleep 3; souris "$x" "$y"; clic
        F=$PWD/build/wine-${p%%:*}.ppm; t=0
        until sleep 10; photo "$F"; python3 "$(dirname "$0")/photo-blocnotes.py" programme "${p%%:*}" "$PRECEDENTE" "$F" > /dev/null; do
            t=$((t + 12)); [ $t -ge 240 ] && break
        done
        PRECEDENTE=$F
    done
fi
arreter
cp "$TRAVAIL/x.txt" "$(dirname "$RACINE")/test-blocnotes.txt"
SORTIE=$TRAVAIL/essai.txt                   # le journal garde (test-wine.txt) reste celui des .exe
python3 "$(dirname "$0")/photo-blocnotes.py" "$AVANT" "$APRES" || echecs=$((echecs + 1))
python3 "$(dirname "$0")/photo-blocnotes.py" fenetres "$APRES" "$REDUIT" "$REVENU" "$TIRE" || echecs=$((echecs + 1))
python3 "$(dirname "$0")/photo-blocnotes.py" cotes "$TIRE" "$COTE_LINUX" "$COTE_WINE" || echecs=$((echecs + 1))
PRECEDENTE=$PWD/build/wine-0.ppm
for p in $PROGRAMMES; do
    F=$PWD/build/wine-${p%%:*}.ppm
    python3 "$(dirname "$0")/photo-blocnotes.py" programme "${p%%:*}" "$PRECEDENTE" "$F" || echecs=$((echecs + 1))
    PRECEDENTE=$F
done
if tr -d '\r' < "$TRAVAIL/x.txt" | sed -n '/sh -i/,$p' | grep -aqE 'Programme arrete|PANIQUE'; then
    echo "  [ECHEC] un programme ou le noyau a plante sous X :"
    tr -d '\r' < "$TRAVAIL/x.txt" | sed -n '/sh -i/,$p' | grep -aE -A1 'Programme arrete|PANIQUE' | head -8
    echecs=$((echecs + 1))
else
    echo "  [ok] aucun plantage sous X (ni Xorg, ni Wine, ni le noyau)"
fi

if [ $echecs -eq 0 ]; then echo "==> test-wine : tout est juste"; else echo "==> test-wine : $echecs echec(s)"; fi
exit $echecs
