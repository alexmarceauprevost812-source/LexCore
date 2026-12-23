#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - verifie les photos du Bloc-notes de Wine sous X (QEMU screendump, PPM).
# Usage : outils/photo-blocnotes.py fenetre <photo>     (code 0 si la fenetre est la)
#         outils/photo-blocnotes.py <avant.ppm> <apres.ppm>
#         outils/photo-blocnotes.py cadre <photo>   (ecrit : gauche haut droite bas)
#         outils/photo-blocnotes.py fenetres <apres> <reduit> <revenu> <tire>
#   avant : la fenetre du Bloc-notes est ouverte sur le fond trame de X : la barre de
#           titre bleue du gestionnaire de fenetres, sa barre de menus (le gris des fenetres de Wine,
#           212,208,200) et, dessous, la zone de texte blanche et vide ;
#   apres : le texte tape au clavier est dessine en haut de la zone de texte ;
#   reduit : la fenetre est partie ; revenu : elle est la, au meme endroit, avec son
#           texte, et ce qu'on tape s'y ajoute ; tire : son coin tire de -120-80, elle
#           a rapetisse d'autant, et Wine a redessine dedans.
import sys

GRIS = (212, 208, 200)
BLEU = (31, 78, 121)    # la barre de titre active de bureau/fenetres.c (et de xorg/twmrc)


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


def part(rvb, y, x0, x1, couleur):
    return sum(1 for x in range(x0, x1) if rvb(x, y) == couleur) / (x1 - x0)


def trouver_fenetre(rvb):
    """La ligne du haut de la zone de texte (sous la barre de menus), ou None."""
    for y in range(0, 300):
        if part(rvb, y, 100, 600, GRIS) > 0.95:              # la barre de menus
            for y2 in range(y + 1, y + 40):
                if part(rvb, y2, 30, 600, (255, 255, 255)) > 0.98:
                    return y2
            return None
    return None


def titre_bleu(rvb, haut):
    """La barre de titre du gestionnaire, au-dessus de la barre de menus (au moins 40 % de bleu :
    celle de la fenetre qui a le clavier est tramee en partie)."""
    return any(part(rvb, y, 100, 600, BLEU) > 0.4 for y in range(max(0, haut - 60), haut))


def sombres(rvb, x0, y0, x1, y1):
    return sum(1 for y in range(y0, y1) for x in range(x0, x1) if sum(rvb(x, y)) < 300)


def cadre(rvb):
    """Le cadre de lexos-fenetres : (gauche, haut, droite, bas) compris, par sa barre de titre, ou None."""
    haut = trouver_fenetre(rvb)
    if haut is None:
        return None
    ligne = next((y for y in range(max(0, haut - 60), haut) if part(rvb, y, 100, 500, BLEU) > 0.95), None)
    if ligne is None:
        return None
    gauche = droite = 300
    while gauche > 0 and rvb(gauche - 1, ligne) == BLEU:
        gauche -= 1
    while droite < 1023 and rvb(droite + 1, ligne) == BLEU:
        droite += 1
    bas = ligne
    while bas < 735 and rvb(gauche + 1, bas + 1) == BLEU:
        bas += 1
    return gauche, ligne, droite, bas


if len(sys.argv) == 3 and sys.argv[1] == "cadre":
    c = cadre(lire(sys.argv[2])[2])
    if c is None:
        sys.exit(1)
    print(*c)
    sys.exit(0)

if len(sys.argv) == 3 and sys.argv[1] == "fenetre":
    try:
        _, _, rvb = lire(sys.argv[2])
    except (OSError, ValueError, IndexError):
        sys.exit(1)
    sys.exit(0 if trouver_fenetre(rvb) is not None else 1)

echecs = 0


def voir(ok, quoi):
    global echecs
    print("  [%s] %s" % ("ok" if ok else "ECHEC", quoi))
    if not ok:
        echecs += 1


if len(sys.argv) == 6 and sys.argv[1] == "fenetres":
    try:
        apres, reduit, revenu, tire = (lire(c)[2] for c in sys.argv[2:6])
    except (OSError, IndexError, ValueError) as e:
        print("  [ECHEC] les photos du Bloc-notes manquent (%s)" % e)
        sys.exit(1)
    a, b, c = cadre(apres), cadre(revenu), cadre(tire)
    voir(trouver_fenetre(reduit) is None and reduit(300, 200) != (255, 255, 255), "Reduire : le Bloc-notes est cache")
    voir(a is not None and a == b, "un clic dans la barre : il est revenu a sa place %s" % (b,))
    if a and b:
        haut = trouver_fenetre(apres)
        n_apres, n_revenu = (sombres(r, a[0] + 6, haut, 400, haut + 20) for r in (apres, revenu))
        voir(n_revenu > n_apres + 40, "avec son texte et le clavier (%d -> %d pixels sombres)" % (n_apres, n_revenu))
    voir(a is not None and c is not None and c[:2] == a[:2] and (a[2] - c[2], a[3] - c[3]) == (120, 80),
         "son coin tire de -120-80 : il va jusqu'a %s" % (c,))
    if c:
        haut = trouver_fenetre(tire)
        blancs = sum(1 for y in range(haut + 30, c[3] - 60) for x in range(c[0] + 10, c[2] - 30) if tire(x, y) == (255, 255, 255))
        voir(blancs > 0.98 * (c[3] - 60 - haut - 30) * (c[2] - c[0] - 40), "et Wine a redessine sa zone de texte dedans")
    sys.exit(1 if echecs else 0)

try:
    _, _, avant = lire(sys.argv[1])
    _, _, apres = lire(sys.argv[2])
except (OSError, IndexError, ValueError) as e:
    print("  [ECHEC] les photos du Bloc-notes manquent (%s)" % e)
    sys.exit(1)

haut = trouver_fenetre(avant)
voir(haut is not None, "la fenetre du Bloc-notes est ouverte (barre de menus grise, zone de texte blanche)")
if haut is not None:
    voir(titre_bleu(avant, haut), "lexos-fenetres : le Bloc-notes a sa barre de titre")
    blancs = sum(1 for y in range(haut + 30, haut + 330) for x in range(30, 600) if avant(x, y) == (255, 255, 255))
    voir(blancs > 0.98 * 300 * 570, "la zone de texte est grande (au moins 570 x 300) et vide au depart")
    n_avant, n_apres = sombres(avant, 6, haut, 400, haut + 20), sombres(apres, 6, haut, 400, haut + 20)
    voir(n_apres > n_avant + 100,
         "le texte tape au clavier est dessine dans le Bloc-notes (%d -> %d pixels sombres)" % (n_avant, n_apres))
sys.exit(1 if echecs else 0)
