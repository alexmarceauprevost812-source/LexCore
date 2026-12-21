#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - ce que les scripts postinst de Debian font d'habitude (LexCore n'a pas dpkg) :
#   - les index des polices bitmap (fonts.dir, fonts.alias) : sans la police "fixed",
#     Xorg refuse de demarrer ;
#   - la configuration de Xorg (xorg/xorg.conf) ;
#   - le dossier des prises de X (/tmp/.X11-unix est cree au demarrage par LexCore).
# mkfontscale est le vrai programme i386 de Debian, lance ici sur la machine (WSL ou
# CI, qui savent faire tourner du 32 bits) avec les bibliotheques qu'on vient d'extraire.
# Usage : xorg/preparer.sh <racine extraite>
set -e
R=$1
ICI=$(dirname "$0")
lancer() {
    LD_LIBRARY_PATH="$R/usr/lib/i386-linux-gnu" "$@"
}
for d in "$R"/usr/share/fonts/X11/*/; do
    case "$d" in */encodings/) continue ;; esac
    lancer "$R/usr/bin/mkfontscale" -b -s -l -e "$R/usr/share/fonts/X11/encodings" \
        -e "$R/usr/share/fonts/X11/encodings/large" "$d"
    # les fonts.dir nomment les encodages par leur chemin ici : on remet celui de LexCore
    [ -f "$d/encodings.dir" ] && sed -i "s#$R##g" "$d/encodings.dir"
    nom=$(basename "$d")
    if ls "$R/etc/X11/fonts/$nom"/*.alias > /dev/null 2>&1; then
        cat "$R/etc/X11/fonts/$nom"/*.alias > "$d/fonts.alias"
    fi
done
# Comme une image Debian minimale : sans manuels, traductions ni documentation, sauf
# les fichiers copyright (les licences de chaque paquet). Les pilotes 3D de Mesa
# (dri) ne servent pas a fbdev : ils ne vont pas sur le disque.
find "$R/usr/share/doc" -type f ! -name copyright -delete
find "$R/usr/share/doc" -type d -empty -delete
rm -rf "$R/usr/share/man" "$R/usr/share/locale" "$R/usr/share/info" "$R/usr/lib/i386-linux-gnu/dri"
mkdir -p "$R/etc/X11"
cp "$ICI/xorg.conf" "$R/etc/X11/xorg.conf"
[ -f "$R/usr/share/fonts/X11/misc/fonts.dir" ] && grep -q "^fixed" "$R/usr/share/fonts/X11/misc/fonts.alias" || {
    echo "ECHEC : la police fixed n'est pas indexee"; exit 1; }
echo "==> X prepare : $(grep -c . "$R/usr/share/fonts/X11/misc/fonts.dir") polices bitmap indexees"
