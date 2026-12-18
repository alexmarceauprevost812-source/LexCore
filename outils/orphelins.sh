#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - fabrique sur le disque des fichiers "orphelins", comme si la machine
# avait ete coupee pendant qu'ils etaient effaces mais encore ouverts : plus aucun
# nom, liens a 0, mais inode et blocs toujours marques pris.
# LexCore doit les liberer au demarrage ; e2fsck verifie ensuite le disque.
# Usage : outils/orphelins.sh <disque>   (avec debugfs, d'e2fsprogs)
set -e
DISQUE=$1
DONNEES=$(mktemp)
COMMANDES=$(mktemp)
trap 'rm -f "$DONNEES" "$COMMANDES"' EXIT
seq 1 3000 > "$DONNEES"                          # environ 14 Ko : des blocs a rendre

# Le dossier orphelin a retire son ".." du compte de liens de la racine (comme rmdir)
liens_racine=$(debugfs -R "stat /" "$DISQUE" 2>/dev/null | sed -n 's/.*Links: \([0-9]*\).*/\1/p')

cat > "$COMMANDES" <<FIN
write $DONNEES /orphelin-fichier
symlink /orphelin-lien /un/chemin/assez/long/pour/ne/pas/tenir/dans/l/inode/lui/meme/a/plus/de/soixante/octets
mkdir /orphelin-dossier
sif /orphelin-fichier links_count 0
sif /orphelin-lien links_count 0
sif /orphelin-dossier links_count 0
unlink /orphelin-fichier
unlink /orphelin-lien
unlink /orphelin-dossier
sif / links_count $liens_racine
FIN
debugfs -w -f "$COMMANDES" "$DISQUE" > /dev/null 2>&1
if e2fsck -fn "$DISQUE" > /dev/null 2>&1; then
    echo "==> orphelins : ECHEC, debugfs n'a pas fabrique d'orphelin (e2fsck ne voit rien)"
else
    echo "==> 3 fichiers orphelins fabriques (e2fsck les voit : le disque n'est pas propre avant le demarrage)"
fi
