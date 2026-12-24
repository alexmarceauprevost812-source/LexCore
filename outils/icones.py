#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# LexOS - dessine les icones du bureau (dock et barre des taches), sans aucune image
# de depart : tout est fait ici, pour LexOS. Usage : outils/icones.py <dossier>
# Chaque icone est un carre de 80 points, RVBA, au format PAM ; le bureau la reduit.
import math
import os
import sys

C = 80
ORANGE, CLAIR, NUIT, BLANC = (255, 106, 0), (255, 170, 80), (24, 25, 29), (244, 244, 246)


def boite(x0, y0, x1, y1, r=0.0):                   # la distance au bord : negative en dedans
    cx, cy, l, h = (x0 + x1) / 2, (y0 + y1) / 2, (x1 - x0) / 2 - r, (y1 - y0) / 2 - r

    def f(x, y):
        dx, dy = abs(x - cx) - l, abs(y - cy) - h
        return math.hypot(max(dx, 0), max(dy, 0)) + min(max(dx, dy), 0) - r
    return f


def ellipse(cx, cy, a, b):
    def f(x, y):
        k = math.hypot((x - cx) / a, (y - cy) / b)
        return (k - 1) * min(a, b)
    return f


def trait(x0, y0, x1, y1, e):                       # un trait de largeur 2 e, aux bouts ronds
    def f(x, y):
        dx, dy = x1 - x0, y1 - y0
        t = max(0, min(1, ((x - x0) * dx + (y - y0) * dy) / (dx * dx + dy * dy)))
        return math.hypot(x - x0 - t * dx, y - y0 - t * dy) - e
    return f


def polygone(points):
    def f(x, y):
        d, dedans = 1e9, False
        for (xa, ya), (xb, yb) in zip(points, points[1:] + points[:1]):
            d = min(d, trait(xa, ya, xb, yb, 0)(x, y))
            if (ya > y) != (yb > y) and x < xa + (y - ya) * (xb - xa) / (yb - ya):
                dedans = not dedans
        return -d if dedans else d
    return f


def anneau(cx, cy, r, e):
    return lambda x, y: abs(math.hypot(x - cx, y - cy) - r) - e


def dessiner(couches):
    """Chaque couche : une forme, la couleur du haut, celle du bas."""
    sortie = bytearray()
    for j in range(C):
        for i in range(C):
            r = v = b = a = 0.0
            for forme, haut, bas in couches:
                k = max(0.0, min(1.0, 0.5 - forme(i + 0.5, j + 0.5)))
                if k:
                    c = [h + (n - h) * j / C for h, n in zip(haut, bas)]
                    n = k + a * (1 - k)
                    r, v, b = ((c[m] * k + p * a * (1 - k)) / n for m, p in enumerate((r, v, b)))
                    a = n
            sortie += bytes(int(round(q)) for q in (r, v, b, a * 255))
    return bytes(sortie)


L = polygone([(36, 6), (56, 6), (36, 55), (76, 55), (62, 74), (8, 74), (6, 66)])
TUILE = boite(3, 3, 77, 77, 14)
ICONES = {
    "lexos": [(L, CLAIR, (255, 84, 0))],
    "rechercher": [(anneau(34, 34, 21, 4), BLANC, BLANC), (trait(51, 51, 70, 70, 5), BLANC, BLANC)],
    "fichiers": [(boite(6, 14, 40, 40, 6), (214, 84, 0), (214, 84, 0)), (boite(6, 22, 74, 68, 6), (214, 84, 0), (214, 84, 0)),
                 (boite(6, 30, 74, 68, 6), CLAIR, ORANGE)],
    "terminal": [(TUILE, (70, 73, 82), NUIT), (boite(6, 6, 74, 74, 11), NUIT, (12, 13, 15)),
                 (trait(20, 26, 36, 40, 3.5), ORANGE, ORANGE), (trait(36, 40, 20, 54, 3.5), ORANGE, ORANGE),
                 (trait(42, 56, 60, 56, 3.5), BLANC, BLANC)],
    "blocnotes": [(boite(12, 4, 68, 76, 7), BLANC, (205, 207, 214)), (boite(12, 4, 68, 20, 6), CLAIR, ORANGE)]
                 + [(trait(22, y, 58 - 14 * (y == 64), y, 2), (120, 123, 132), (120, 123, 132)) for y in (31, 42, 53, 64)],
    "horloge": [(ellipse(40, 40, 37, 37), CLAIR, ORANGE), (ellipse(40, 40, 31, 31), (38, 40, 46), NUIT)]
               + [(trait(40 + 25 * math.sin(h), 40 - 25 * math.cos(h), 40 + 27 * math.sin(h), 40 - 27 * math.cos(h), 1.5), BLANC, BLANC)
                  for h in (math.pi * k / 6 for k in range(12))]
               + [(trait(40, 40, 40, 20, 3), BLANC, BLANC), (trait(40, 40, 54, 48, 3), ORANGE, ORANGE), (ellipse(40, 40, 4, 4), BLANC, BLANC)],
    "yeux": [(ellipse(22, 40, 18, 28), BLANC, (205, 207, 214)), (ellipse(58, 40, 18, 28), BLANC, (205, 207, 214)),
             (ellipse(27, 47, 8, 11), ORANGE, ORANGE), (ellipse(63, 47, 8, 11), ORANGE, ORANGE),
             (ellipse(28, 48, 4, 6), NUIT, NUIT), (ellipse(64, 48, 4, 6), NUIT, NUIT)],
}


# Les dessins au trait du look Professionnel : un crayon rond de 2 sur une feuille de 24, tout orange.
VIF, K, E = (255, 106, 26), C / 24, C / 24


def ligne(*points):
    return [trait(xa * K, ya * K, xb * K, yb * K, E) for (xa, ya), (xb, yb) in zip(points, points[1:])]


def contour(x0, y0, x1, y1, r):
    f = boite(x0 * K, y0 * K, x1 * K, y1 * K, r * K)
    return [lambda x, y: abs(f(x, y)) - E]


def rond(cx, cy, r):
    return [anneau(cx * K, cy * K, r * K, E)]


def point(cx, cy, r=1.2):
    return [ellipse(cx * K, cy * K, r * K, r * K)]


def ovale(cx, cy, a, b):
    f = ellipse(cx * K, cy * K, a * K, b * K)
    return [lambda x, y: abs(f(x, y)) - E]


TRAITS = {
    "terminal": contour(3, 4, 21, 20, 3) + ligne((7, 9), (10, 12), (7, 15)) + ligne((12.5, 15.5), (16.5, 15.5)),
    "crayon": ligne((4, 20), (5, 15.5), (16, 4.5), (19.5, 8), (8.5, 19), (4, 20)) + ligne((13.5, 7), (17, 10.5)),
    "calcul": contour(5, 2.5, 19, 21.5, 2.5) + ligne((8.7, 7), (15.3, 7)) + [p for y in (12, 17) for x in (8.8, 12, 15.2) for p in point(x, y)],
    "horloge": rond(12, 12, 9) + ligne((12, 7), (12, 12), (15.5, 14)),
    "note": ligne((14, 3), (6, 3), (5, 4), (5, 20), (6, 21), (18, 21), (19, 20), (19, 8), (14, 3), (14, 8), (19, 8)) + ligne((8.5, 13), (15.5, 13))
            + ligne((8.5, 17), (13, 17)),
    "puce": contour(6, 6, 18, 18, 2) + contour(10, 10, 14, 14, 0.5)
            + [t for k in (9.5, 14.5) for t in ligne((k, 2.5), (k, 5)) + ligne((k, 19), (k, 21.5)) + ligne((2.5, k), (5, k)) + ligne((19, k), (21.5, k))],
    "yeux": ovale(7, 12, 4.2, 7) + ovale(17, 12, 4.2, 7) + point(8.2, 13.5, 1.8) + point(18.2, 13.5, 1.8),
    "info": rond(12, 12, 9) + ligne((12, 11.3), (12, 16.5)) + point(12, 7.7, 1.35),
    "fleche": ligne((5, 12), (19, 12)) + ligne((13, 6), (19, 12), (13, 18)),
}
for nom, formes in TRAITS.items():
    encre = BLANC if nom == "fleche" else VIF
    ICONES["l-" + nom] = [((lambda x, y, fs=formes: min(f(x, y) for f in fs)), encre, encre)]

os.makedirs(sys.argv[1], exist_ok=True)
for nom, couches in ICONES.items():
    with open(os.path.join(sys.argv[1], nom + ".pam"), "wb") as f:
        f.write(b"P7\nWIDTH %d\nHEIGHT %d\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n" % (C, C) + dessiner(couches))
