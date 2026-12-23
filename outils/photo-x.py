#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - verifie les photos du serveur X et du bureau de LexOS (QEMU screendump, PPM).
# Usage : outils/photo-x.py <depart> <souris> <deplace> <texte> <ferme> <agrandi>
#   depart  : le degrade de lexos-fond couvre l'ecran ; les deux xterm sont la (A en
#             +100+80, B en +560+80), chacun avec sa barre de titre : bleue pour celle
#             qui a le clavier (la derniere ouverte), grise pour l'autre ;
#   souris  : le pointeur a quitte le centre ;
#   deplace : la souris a tire la barre de titre de A : A est en +160+120 (bleue, elle a
#             le clavier), et le fond est revenu la ou etait sa barre ;
#   texte   : une ligne tapee au clavier est dessinee dans B, cliquee avant (plus de
#             pixels sombres dans ses lignes de texte qu'avant) ;
#   ferme   : le bouton Fermer de B : le fond est revenu a sa place ;
#   agrandi : le bouton Agrandir de A : sa barre de titre est en haut de l'ecran, et
#             la fenetre couvre l'ecran.
import sys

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
    largeur, hauteur = int(champs[1]), int(champs[2])
    pixels = donnees[pos + 1:]

    def rvb(x, y):
        i = (y * largeur + x) * 3
        return tuple(pixels[i:i + 3])
    return largeur, hauteur, rvb


HAUT, BAS = (0x0b, 0x1d, 0x33), (0x1f, 0x4e, 0x79)   # le degrade de bureau/fond.c


def fond_attendu(y, hauteur):
    b = y - y % 4                                       # des bandes de 4 lignes
    return tuple(HAUT[i] + (BAS[i] - HAUT[i]) * b // hauteur for i in range(3))


def fond(rvb, hauteur, x0, y0, x1, y1):
    """Le degrade de LexOS, exactement (a 2 pres), dans tout le rectangle."""
    for y in range(y0, y1):
        a = fond_attendu(y, hauteur)
        for x in range(x0, x1):
            if any(abs(c - e) > 2 for c, e in zip(rvb(x, y), a)):
                return False
    return True


def sombres(rvb, x0, y0, x1, y1):
    return sum(1 for y in range(y0, y1) for x in range(x0, x1) if sum(rvb(x, y)) < 300)


ACTIF, INACTIF = (0x1f, 0x4e, 0x79), (0x6b, 0x7f, 0x93)   # bureau/fenetres.c


def barre_titre(rvb, x, y, couleur):
    """La barre de titre (24 lignes) d'une fenetre dont le cadre commence en (x, y) : de
    la couleur donnee sur au moins 85 % (le titre y est ecrit, en blanc)."""
    n = sum(1 for yy in range(y + 2, y + 22) for xx in range(x + 30, x + 300) if rvb(xx, yy) == couleur)
    return n > 0.85 * 20 * 270


try:
    l, h, depart = lire(sys.argv[1])
    souris, deplace, texte, ferme, agrandi = (lire(c)[2] for c in sys.argv[2:7])
except (OSError, IndexError, ValueError) as e:
    print("  [ECHEC] les photos du serveur X manquent (%s)" % e)
    sys.exit(1)

voir(fond(depart, h, 20, 20, 80, 50) and fond(depart, h, 20, 700, 300, 760) and depart(20, 20) != depart(20, 740),
     "le degrade de LexOS couvre l'ecran (la console de LexCore n'est plus la)")
voir(sum(1 for y in range(300, 440) for x in range(380, 640) if min(depart(x, y)) > 200) > 1500,
     "\"LexOS\" est ecrit au milieu du fond")
blancs = sum(1 for y in range(180, 270) for x in range(110, 460) if min(depart(x, y)) > 200)
voir(blancs > 0.98 * 90 * 350, "la fenetre de xterm A est ouverte (blanche, en +100+80)")
actives = [barre_titre(depart, x, 56, ACTIF) for x in (99, 559)]
inactives = [barre_titre(depart, x, 56, INACTIF) for x in (99, 559)]
voir(all(a or i for a, i in zip(actives, inactives)) and actives.count(True) == 1,
     "lexos-fenetres : les deux fenetres ont leur barre de titre, une seule a le clavier (la derniere ouverte)")
cx, cy = l // 2, h // 2
centre = [(x, y) for y in range(cy - 2, cy + 20) for x in range(cx - 2, cx + 14)]
voir(sum(1 for p in centre if depart(*p) != souris(*p)) > 20, "la souris a bouge : le pointeur a quitte le centre")
voir(barre_titre(deplace, 159, 96, ACTIF) and fond(deplace, h, 104, 60, 150, 92),
     "tiree par sa barre de titre, la fenetre A a suivi la souris (+100+80 -> +160+120) et pris le clavier")
avant, apres = sombres(deplace, 562, 82, 920, 280), sombres(texte, 562, 82, 920, 280)
voir(apres > avant + 150, "la ligne tapee au clavier est dessinee dans B, cliquee (%d -> %d pixels sombres)" % (avant, apres))
voir(fond(ferme, h, 600, 100, 900, 270), "le bouton Fermer : la fenetre B est partie")
blancs = sum(1 for y in range(300, 700) for x in range(100, 900) if min(agrandi(x, y)) > 200)
voir(barre_titre(agrandi, 0, 0, ACTIF) and blancs > 0.98 * 400 * 800,
     "le bouton Agrandir : la fenetre A couvre l'ecran")
sys.exit(1 if echecs else 0)
