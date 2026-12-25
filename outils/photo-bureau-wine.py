#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - verifie les photos du bureau du cote Wine (outils/test-bureau-wine.sh).
# Usage : outils/photo-bureau-wine.py <debut du nom des photos>
import sys

echecs = 0


def voir(ok, quoi):
    global echecs
    print("  [%s] %s" % ("ok" if ok else "ECHEC", quoi))
    echecs += not ok


def lire(nom):
    with open("%s-%s.ppm" % (sys.argv[1], nom), "rb") as f:
        d = f.read()
    l, h = (int(n) for n in d.split(maxsplit=4)[1:3])
    if (l, h) != (1024, 768):
        raise ValueError("%s : %d x %d" % (nom, l, h))
    px = d[len(d) - l * h * 3:]
    return lambda x, y: tuple(px[(y * l + x) * 3:(y * l + x) * 3 + 3])


def compter(p, zone, f):
    x0, y0, x1, y1 = zone
    return sum(1 for y in range(y0, y1) for x in range(x0, x1) if f(p(x, y)))


def orange(c):
    return c[0] > 180 and 50 < c[1] < 180 and c[2] < 70


def vert(c):
    return c[1] > 200 and c[0] < 120 and c[2] < 90


# Ou regarder (1024 x 768) :
TRAIT = (633, 652, 640, 710)        # le trait orange a gauche d'un message, le plus bas des trois
PASTILLE = (97, 118, 148, 143)      # « Tout », en vert, en haut du classeur de l'Atelier
TITRE = (100, 120, 500, 134)        # la barre de titre de la Corbeille quand elle a le clavier
DOSSIER = (30, 35, 66, 95)          # l'icone « Fichiers » du bureau, en haut a gauche
BARRE = (100, 726, 400, 732)        # le trait orange en haut de la barre du bas

try:
    p = {n: lire(n) for n in ("avant", "message", "parti", "atelier", "ferme", "bureau2", "bureau1", "verrouille", "mauvais", "ouvert")}
except (OSError, ValueError) as e:
    print("  [ECHEC] une photo manque ou n'est pas de la bonne taille : %s" % e)
    sys.exit(1)

n = [compter(p[x], TRAIT, orange) for x in ("avant", "message", "parti")]
voir(n[0] == 0 and n[1] > 150, "le message parait en bas a droite, avec son trait orange (%d points, %d avant)" % (n[1], n[0]))
voir(n[2] == 0, "il repart tout seul (%d points)" % n[2])
n = [compter(p[x], PASTILLE, vert) for x in ("message", "atelier", "ferme")]
voir(n[0] == 0 and n[1] > 500, "le bouton de l'Atelier ouvre le classeur (%d points verts, %d avant)" % (n[1], n[0]))
voir(n[2] == 0, "le meme bouton le referme (%d points)" % n[2])
n = [compter(p[x], TITRE, orange) for x in ("ferme", "bureau2", "bureau1")]
voir(n[0] > 3000 and n[1] == 0, "Ctrl+Alt+2 : un autre bureau, sans la fenetre de la Corbeille (%d points de sa barre, %d avant)" % (n[1], n[0]))
voir(n[2] > 3000, "Ctrl+Alt+1 : on revient, elle est la (%d points)" % n[2])
for nom, quoi in (("verrouille", "Ctrl+Alt+V : l'ecran est verrouille, ni icones ni barre"), ("mauvais", "un mauvais code : toujours verrouille")):
    a, b = compter(p[nom], DOSSIER, orange), compter(p[nom], BARRE, orange)
    voir(a == 0 and b == 0, "%s (%d et %d points)" % (quoi, a, b))
a, b = compter(p["ouvert"], DOSSIER, orange), compter(p["ouvert"], BARRE, orange)
voir(a > 800 and b > 200, "le bon code : le bureau revient (%d et %d points)" % (a, b))
sys.exit(1 if echecs else 0)
