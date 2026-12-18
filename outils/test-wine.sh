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

demarrer() {   # $1 = disque, $2 = fichier de sortie
    mkfifo "$TRAVAIL/clavier"
    qemu-system-i386 -m 256 -kernel "$NOYAU" -drive file="$1",format=raw,if=ide,index=0 \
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
if [ ! -f "$PREFIXE/.pret" ] || [ "$WINESERVER" -nt "$PREFIXE/.pret" ]; then
    echo "==> Preparation du dossier de Wine (wineboot -i) : 10 a 20 minutes sous QEMU"
    cp --sparse=always "$PROPRE" "$TRAVAIL/boot.img"
    demarrer "$TRAVAIL/boot.img" "$TRAVAIL/boot.txt"
    attendre 'lexcore.*>' 300 || exit 1
    taper "sh -i"
    taper "export WINEDEBUG=-all"
    taper "/opt/wine/bin/wine wineboot -i; echo code-boot=\$?"
    attendre 'code-boot=[0-9]' 1800 || exit 1
    taper "/opt/wine/bin/wineserver -k; sync; echo fini-boot"
    attendre '^fini-boot' 120 || exit 1
    sleep 3
    arreter
    rm -rf "$PREFIXE" "$PREFIXE.tmp" && mkdir -p "$PREFIXE.tmp"
    debugfs -R "rdump /root/.wine $PREFIXE.tmp" "$TRAVAIL/boot.img" > /dev/null 2>&1
    if [ ! -f "$PREFIXE.tmp/.wine/system.reg" ]; then
        echo "  [ECHEC] wineboot n'a pas cree /root/.wine/system.reg"; exit 1
    fi
    rm -f "$TRAVAIL/boot.img"
    touch "$PREFIXE.tmp/.pret" && mv "$PREFIXE.tmp" "$PREFIXE"
    echo "  [ok] dossier de Wine pret ($PREFIXE)"
fi

# ---- Disque neuf : la racine du jour + le dossier de Wine ----
cp -a "$RACINE" "$TRAVAIL/racine"
rm -rf "$TRAVAIL/racine/root/.wine" && cp -a "$PREFIXE/.wine" "$TRAVAIL/racine/root/.wine"
dd if=/dev/zero of="$TRAVAIL/essai.img" bs=1M count=0 seek=2048 status=none
mke2fs -q -F -t ext2 -b 1024 -d "$TRAVAIL/racine" "$TRAVAIL/essai.img" 2095104
rm -rf "$TRAVAIL/racine"

# ---- 2. Les .exe par Wine ----
echo "==> bonjour.exe par le Portail et Wine, puis cmd.exe (quelques minutes)"
demarrer "$TRAVAIL/essai.img" "$TRAVAIL/essai.txt"
attendre 'lexcore.*>' 300 || exit 1
taper "sh -i"
taper "export WINEDEBUG=-all"
taper "bonjour.exe un deux; echo code-portail=\$?"
attendre 'code-portail=[0-9]' 900
taper "/opt/wine/bin/wine cmd /c set /a 6*7; echo; echo code-cmd=\$?"   # 42 : absent de la commande tapee
attendre 'code-cmd=[0-9]' 900
taper "/opt/wine/bin/wineserver -k; sync; echo fini-wine"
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

if [ $echecs -eq 0 ]; then echo "==> test-wine : tout est juste"; else echo "==> test-wine : $echecs echec(s)"; fi
exit $echecs
