#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - verifie les photos du serveur X (QEMU screendump, PPM).
# Usage : outils/photo-x.py <depart.ppm> <souris.ppm> <deplace.ppm> <texte.ppm>
#   depart  : le fond trame de X (-retro : un motif de 4 x 4) couvre l'ecran ; les deux
#             xterm sont la, chacun avec la barre de titre bleue de twm (A en +100+80,
#             B en +560+80) ; le pointeur est au centre (le trame y est derange) ;
#   souris  : le pointeur a quitte le centre (le trame y est intact) ;
#   deplace : la souris a tire la barre de titre de A : A est en +160+120, et le fond
#             est revenu la ou etait sa barre ;
#   texte   : une ligne tapee au clavier est dessinee dans A (plus de pixels sombres
#             dans ses lignes de texte qu'avant).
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

    def lum(x, y):
        i = (y * largeur + x) * 3
        return (pixels[i] + pixels[i + 1] + pixels[i + 2]) // 3
    return largeur, hauteur, lum


def trame_intacte(lum, x0, y0, x1, y1):
    """Le trame de -retro : un motif de 4 x 4 pixels qui se repete, ni tout noir ni tout blanc."""
    clairs = 0
    for y in range(y0, y1):
        for x in range(x0, x1):
            c = lum(x, y) > 127
            if c != (lum(x + 4, y) > 127) or c != (lum(x, y + 4) > 127):
                return False
            clairs += c
    n = (x1 - x0) * (y1 - y0)
    return 0 < clairs < n


def sombres(lum, x0, y0, x1, y1):
    return sum(1 for y in range(y0, y1) for x in range(x0, x1) if lum(x, y) < 100)


BLEU = (31, 78, 121)    # TitleBackground de xorg/twmrc


def barre_titre(rvb, x, y):
    """La barre de titre de twm d'une fenetre dont le cadre commence en (x, y) : bleue
    (au moins 40 % : celle qui a le clavier est tramee en partie, et le titre est ecrit)."""
    n = sum(1 for yy in range(y + 2, y + 18) for xx in range(x + 30, x + 330) if rvb(xx, yy) == BLEU)
    return n > 0.4 * 16 * 300


def lire_rvb(chemin):
    with open(chemin, "rb") as f:
        donnees = f.read()
    champs, pos = [], 0
    while len(champs) < 4:
        while donnees[pos:pos + 1].isspace():
            pos += 1
        debut = pos
        while not donnees[pos:pos + 1].isspace():
            pos += 1
        champs.append(donnees[debut:pos])
    largeur, pixels = int(champs[1]), donnees[pos + 1:]
    return lambda x, y: tuple(pixels[(y * largeur + x) * 3:(y * largeur + x) * 3 + 3])


try:
    l, h, depart = lire(sys.argv[1])
    _, _, souris = lire(sys.argv[2])
    _, _, deplace = lire(sys.argv[3])
    _, _, texte = lire(sys.argv[4])
    depart_rvb, deplace_rvb = lire_rvb(sys.argv[1]), lire_rvb(sys.argv[3])
except (OSError, IndexError, ValueError) as e:
    print("  [ECHEC] les photos du serveur X manquent (%s)" % e)
    sys.exit(1)

voir(trame_intacte(depart, 20, 20, 80, 60) and trame_intacte(depart, 700, 600, 1000, 740),
     "le fond trame de X couvre l'ecran (la console de LexCore n'est plus la)")
blancs = sum(1 for y in range(200, 290) for x in range(110, 460) if depart(x, y) > 200)
voir(blancs > 0.98 * 90 * 350, "la fenetre de xterm A est ouverte (blanche, en +100+80)")
voir(barre_titre(depart_rvb, 100, 80) and barre_titre(depart_rvb, 560, 80),
     "twm : les deux fenetres ont leur barre de titre")
cx, cy = l // 2, h // 2
voir(not trame_intacte(depart, cx - 8, cy - 8, cx + 8, cy + 8), "le pointeur est au centre au depart")
voir(trame_intacte(souris, cx - 8, cy - 8, cx + 8, cy + 8), "la souris a bouge : le pointeur a quitte le centre")
voir(barre_titre(deplace_rvb, 160, 120) and trame_intacte(deplace, 104, 84, 152, 116),
     "twm : tiree par sa barre de titre, la fenetre A a suivi la souris (+100+80 -> +160+120)")
avant, apres = sombres(deplace, 162, 141, 526, 260), sombres(texte, 162, 141, 526, 260)
voir(apres > avant + 150, "la ligne tapee au clavier est dessinee dans A (%d -> %d pixels sombres)" % (avant, apres))
sys.exit(1 if echecs else 0)
