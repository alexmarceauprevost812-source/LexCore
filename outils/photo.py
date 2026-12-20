#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - verifie les photos de l'ecran prises par QEMU (screendump, format PPM).
# Usage : outils/photo.py <police.psf> <photo-console.ppm> <photo-dessin.ppm>
#   console : l'ecran n'est pas noir ; la barre d'etat orange est en haut, avec
#             " LexCore" dessine point par point avec la police Terminus ; une
#             ligne connue, avec ses accents, se lit telle quelle.
#   dessin  : /bin/dessin a peint un degrade et un carre orange de 200 x 200 au centre.
import sys

ORANGE = (0xFF, 0x8C, 0x00)
NOIR = (0, 0, 0)
GRIS_CLAIR = (0xAA, 0xAA, 0xAA)
TEXTE_CONNU = "Photo : à é è ç ô É À Ç Œ «LexOS»"
echecs = 0


def voir(ok, quoi):
    global echecs
    print("  [%s] %s" % ("ok" if ok else "ECHEC", quoi))
    if not ok:
        echecs += 1


def lire_ppm(chemin):
    with open(chemin, "rb") as f:
        donnees = f.read()
    champs, pos = [], 0
    while len(champs) < 4:                      # P6 largeur hauteur maximum
        while donnees[pos:pos + 1].isspace():
            pos += 1
        if donnees[pos:pos + 1] == b"#":
            pos = donnees.index(b"\n", pos) + 1
            continue
        debut = pos
        while not donnees[pos:pos + 1].isspace():
            pos += 1
        champs.append(donnees[debut:pos])
    if champs[0] != b"P6" or champs[3] != b"255":
        raise ValueError("pas un PPM P6 de 8 bits")
    largeur, hauteur = int(champs[1]), int(champs[2])
    return largeur, hauteur, donnees[pos + 1:pos + 1 + largeur * hauteur * 3]


class Photo:
    def __init__(self, chemin):
        self.largeur, self.hauteur, self.octets = lire_ppm(chemin)

    def pixel(self, x, y):
        i = (y * self.largeur + x) * 3
        return tuple(self.octets[i:i + 3])


def lire_police(chemin):
    with open(chemin, "rb") as f:
        p = f.read()
    assert p[0] == 0x36 and p[1] == 0x04 and p[3] == 16 and p[2] & 3 == 3, "PSF 1 de 512 glyphes attendu"
    glyphes = [p[4 + g * 16:4 + g * 16 + 16] for g in range(512)]
    table, pos, g, suite = {}, 4 + 512 * 16, 0, False
    while g < 512 and pos + 1 < len(p):
        u = p[pos] | p[pos + 1] << 8
        pos += 2
        if u == 0xFFFF:
            g, suite = g + 1, False
        elif u == 0xFFFE:
            suite = True
        elif not suite and u not in table:
            table[u] = g
    return glyphes, table


def texte_ici(photo, police, texte, x0, y0, avant, fond):
    """1 si texte est dessine exactement a (x0, y0) dans ces couleurs"""
    glyphes, table = police
    for k, c in enumerate(texte):
        g = glyphes[table.get(ord(c), table[ord("?")])]
        for y in range(16):
            for x in range(8):
                voulu = avant if g[y] & (0x80 >> x) else fond
                if photo.pixel(x0 + k * 8 + x, y0 + y) != voulu:
                    return False
    return True


def verifier_console(chemin, police):
    photo = Photo(chemin)
    print("  photo de la console : %u x %u" % (photo.largeur, photo.hauteur))
    # sous la barre (un ecran noir n'a que la barre, ou rien) ; du texte allume peu de pixels
    debut = photo.largeur * 16 * 3
    allumes = sum(1 for i in range(debut, len(photo.octets), 3) if photo.octets[i:i + 3] != b"\0\0\0")
    voir(allumes > 1000, "l'ecran n'est pas noir (%u pixels allumes sous la barre)" % allumes)
    orange = sum(1 for y in range(16) for x in range(photo.largeur) if photo.pixel(x, y) == ORANGE)
    voir(orange > 100, "la barre d'etat orange est en haut (%u pixels orange)" % orange)
    voir(texte_ici(photo, police, " LexCore ", 0, 0, ORANGE, NOIR),
         "\" LexCore\" se lit dans la barre, point par point (police Terminus)")
    lignes = [y for y in range(16, photo.hauteur - 15, 16)
              if texte_ici(photo, police, TEXTE_CONNU, 0, y, GRIS_CLAIR, NOIR)]
    voir(len(lignes) >= 1, "\"%s\" se lit a l'ecran, accents compris%s"
         % (TEXTE_CONNU, " (ligne %u)" % (lignes[0] // 16) if lignes else ""))


def verifier_dessin(chemin):
    photo = Photo(chemin)
    l, h = photo.largeur, photo.hauteur
    cx, cy = l // 2, h // 2

    def degrade(x, y):
        r = x * 255 // (l - 1)
        return (r, y * 255 // (h - 1), 255 - r)

    coins = [(cx - 100, cy - 100), (cx + 99, cy - 100), (cx - 100, cy + 99), (cx + 99, cy + 99), (cx, cy)]
    voir(all(photo.pixel(x, y) == ORANGE for x, y in coins), "le carre orange de 200 x 200 est au centre")
    bords = [(cx - 101, cy), (cx + 100, cy), (cx, cy - 101), (cx, cy + 100)]
    points = bords + [(0, 0), (l - 1, h - 1), (l - 1, 0), (0, h - 1), (100, 600), (900, 150)]
    voir(all(photo.pixel(x, y) == degrade(x, y) for x, y in points),
         "le degrade est exact autour du carre et aux quatre coins")


police = lire_police(sys.argv[1])
try:
    verifier_console(sys.argv[2], police)
except (OSError, ValueError) as e:
    voir(False, "photo de la console : %s" % e)
try:
    verifier_dessin(sys.argv[3])
except (OSError, ValueError) as e:
    voir(False, "photo du dessin : %s" % e)
if echecs:
    print("ECHEC : %u verification(s) des photos" % echecs)
    sys.exit(1)
print("==> photos : tout est juste")
