#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - verifie une photo du gros essai d'endurance (QEMU screendump, PPM), au
# retour d'un aller-retour par le Portail, contre la photo du tour d'avant.
# Usage : outils/photo-endurance-x.py <avant.ppm> <apres.ppm> <wine.ppm>
#   - l'ecran n'est pas noir (le fond du bureau l'est presque : 18 a 52, sur trois couleurs) ;
#   - il bouge : ico (en +745+10) et l'aiguille des secondes de xclock (en +745+305)
#     ont change depuis la photo d'avant ;
#   - du cote Wine (Ctrl+Alt+L), le Bloc-notes est toujours la (outils/photo-blocnotes.py),
#     sur le fond lie de vin : ni ico ni xclock n'y sont.
import os
import subprocess
import sys

ICI = os.path.dirname(os.path.abspath(__file__))
echecs = 0


def voir(ok, quoi):
    global echecs
    print("  [%s] %s" % ("ok" if ok else "ECHEC", quoi))
    if not ok:
        echecs += 1


def lire(chemin):
    with open(chemin, "rb") as f:
        donnees = f.read()
    champs, pos = [], 0
    while len(champs) < 4:                      # P6, largeur, hauteur, maximum
        while donnees[pos:pos + 1].isspace():
            pos += 1
        debut = pos
        while not donnees[pos:pos + 1].isspace():
            pos += 1
        champs.append(donnees[debut:pos])
    return int(champs[1]), int(champs[2]), donnees[pos + 1:]


def differents(a, b, largeur, x0, y0, x1, y1):
    n = 0
    for y in range(y0, y1):
        i, j = (y * largeur + x0) * 3, (y * largeur + x1) * 3
        ra, rb = a[i:j], b[i:j]
        if ra != rb:
            n += sum(1 for k in range(0, j - i, 3) if ra[k:k + 3] != rb[k:k + 3])
    return n


try:
    l, h, avant = lire(sys.argv[1])
    l2, h2, apres = lire(sys.argv[2])
    _, _, wine = lire(sys.argv[3])
except (OSError, IndexError, ValueError) as e:
    print("  [ECHEC] une photo manque (%s)" % e)
    sys.exit(1)

# la fenetre d'ico est noire : 6 % de l'ecran ; sans le fond du bureau, il en resterait 30 %
allumes = sum(1 for k in range(0, l2 * h2 * 3, 3 * 7) if apres[k] + apres[k + 1] + apres[k + 2] > 12)
part = allumes / (l2 * h2 / 7)
voir(part > 0.85, "l'ecran n'est pas noir (%d %% des points allumes)" % round(part * 100))
ico = differents(avant, apres, l, 745, 10, 940, 260)
voir(ico > 200, "ico tourne : %d points ont change depuis la photo d'avant" % ico)
horloge = differents(avant, apres, l, 745, 305, 875, 435)
voir(horloge > 10, "xclock avance : %d points ont change depuis la photo d'avant" % horloge)

fenetre = subprocess.run([sys.executable, os.path.join(ICI, "photo-blocnotes.py"), "fenetre", sys.argv[3]])
voir(fenetre.returncode == 0, "cote Wine : le Bloc-notes est toujours la")
bleus = sum(1 for y in range(10, 435, 5) for x in range(755, 940, 5)
            if wine[(y * l + x) * 3 + 1] > 215 or wine[(y * l + x) * 3 + 2] > wine[(y * l + x) * 3] + 20)
# (l'image LexOS Pro n'a ici que du noir et de l'orange ; xclock est blanc, ico a du bleu)
voir(bleus == 0, "cote Wine : ni ico ni xclock (%d points d'une autre couleur)" % bleus)
sys.exit(1 if echecs else 0)
