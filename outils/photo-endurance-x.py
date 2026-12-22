#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - verifie une photo du gros essai d'endurance (QEMU screendump, PPM), au
# retour d'un aller-retour par le Portail, contre la photo du tour d'avant.
# Usage : outils/photo-endurance-x.py <avant.ppm> <apres.ppm>
#   - l'ecran n'est pas noir (ni presque) ;
#   - il bouge : ico (en +745+10) et l'aiguille des secondes de xclock (en +745+290)
#     ont change depuis la photo d'avant ;
#   - le Bloc-notes de Wine est toujours la (outils/photo-blocnotes.py).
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
except (OSError, IndexError, ValueError) as e:
    print("  [ECHEC] une photo manque (%s)" % e)
    sys.exit(1)

allumes = sum(1 for k in range(0, l2 * h2 * 3, 3 * 7) if apres[k] + apres[k + 1] + apres[k + 2] > 60)
part = allumes / (l2 * h2 / 7)
voir(part > 0.25, "l'ecran n'est pas noir (%d %% des points allumes)" % round(part * 100))
ico = differents(avant, apres, l, 745, 10, 1015, 260)
voir(ico > 200, "ico tourne : %d points ont change depuis la photo d'avant" % ico)
horloge = differents(avant, apres, l, 745, 290, 875, 420)
voir(horloge > 10, "xclock avance : %d points ont change depuis la photo d'avant" % horloge)

fenetre = subprocess.run([sys.executable, os.path.join(ICI, "photo-blocnotes.py"), "fenetre", sys.argv[2]])
voir(fenetre.returncode == 0, "le Bloc-notes de Wine est toujours la")
sys.exit(1 if echecs else 0)
