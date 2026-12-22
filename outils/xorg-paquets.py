#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - fabrique la liste des paquets Debian i386 du serveur X (xorg/paquets.txt).
# Usage : outils/xorg-paquets.py <date snapshot, ex. 20261215T000000Z> > xorg/paquets.txt
#
# 1. telecharge InRelease de trixie (et trixie-security) chez snapshot.debian.org,
#    a cette date fixe, et verifie sa signature avec gpgv et la cle des archives Debian ;
# 2. telecharge Packages.xz (main, i386) et verifie son SHA-256 contre InRelease ;
# 3. suit les dependances (Depends, Pre-Depends ; premiere alternative qui existe,
#    paquets virtuels par Provides) a partir des paquets voulus ;
# 4. ecrit une ligne par paquet : <chemin dans pool> <SHA-256> <taille>.
# Le Makefile retelecharge exactement cette liste et verifie chaque empreinte :
# le resultat ne change pas tant que la liste ne change pas.
import hashlib, lzma, os, re, subprocess, sys, tempfile, urllib.request

VOULUS = [
    "xserver-xorg-core", "xserver-xorg-video-fbdev", "xserver-xorg-input-evdev",
    "xkb-data", "x11-xkb-utils", "xterm", "xfonts-base", "xfonts-utils",
    "x11-apps",          # ico, xclock, xeyes : la charge des gros essais d endurance
    "twm",               # le gestionnaire de fenetres : barres de titre, deplacer, focus au clic
]
# Les outils de l'installation Debian (dpkg, debconf, perl...) : LexCore n'en a pas
# besoin pour faire tourner X. keyboard-configuration ne sert qu'a debconf.
IGNORES = {"dpkg", "debconf", "perl-base", "perl", "adduser", "init-system-helpers",
           "keyboard-configuration", "debconf-2.0", "libc-bin", "sensible-utils",
           "lsb-base", "sysvinit-utils", "ucf", "xserver-xorg-legacy", "systemd", "udev",
           "install-info", "x11-common", "man-db",   # man-db : les pages de manuel (x11-apps le demande)
           "menu",   # menu : les menus automatiques de Debian (twm le demande ; LexOS a sa twmrc)
           "libc6"}   # glibc : celle de libc6-i386 (2.41, comme Debian i386) est deja dans /lib32
CLE = "/usr/share/keyrings/debian-archive-keyring.gpg"


def lire(url):
    with urllib.request.urlopen(url, timeout=120) as r:
        return r.read()


def index(base, suite, dossier):
    inrelease = lire(f"{base}/dists/{suite}/InRelease")
    with tempfile.NamedTemporaryFile() as f:
        f.write(inrelease); f.flush()
        r = subprocess.run(["gpgv", "--keyring", CLE, f.name], capture_output=True)
        if r.returncode:
            sys.exit(f"signature de {suite} refusee :\n{r.stderr.decode()}")
    texte = inrelease.decode()
    chemin = "main/binary-i386/Packages.xz"
    m = re.search(r"^SHA256:\n((?: .*\n)+)", texte, re.M)
    attendu = [l.split()[0] for l in m.group(1).splitlines() if l.split()[2] == chemin][0]
    brut = lire(f"{base}/dists/{suite}/{chemin}")
    if hashlib.sha256(brut).hexdigest() != attendu:
        sys.exit(f"Packages.xz de {suite} : mauvaise empreinte")
    paquets = {}
    for bloc in lzma.decompress(brut).decode().split("\n\n"):
        champs, cle = {}, None
        for l in bloc.splitlines():
            if l.startswith((" ", "\t")) and cle:
                champs[cle] += "\n" + l
            elif ":" in l:
                cle, v = l.split(":", 1)
                champs[cle] = v.strip()
        if "Package" in champs:
            champs["_base"] = dossier
            paquets[champs["Package"]] = champs
    return paquets


def main():
    date = sys.argv[1]
    base = f"https://snapshot.debian.org/archive/debian/{date}"
    secu = f"https://snapshot.debian.org/archive/debian-security/{date}"
    paquets = index(base, "trixie", "debian")
    for nom, p in index(secu, "trixie-security", "debian-security").items():   # les correctifs gagnent
        paquets[nom] = p
    fournis = {}
    for nom, p in paquets.items():
        for f in p.get("Provides", "").split(","):
            f = f.strip().split(" ")[0]
            if f: fournis.setdefault(f, nom)

    pris, a_voir = {}, list(VOULUS)
    while a_voir:
        nom = a_voir.pop()
        if nom in pris or nom in IGNORES: continue
        if nom not in paquets:
            if nom in fournis: a_voir.append(fournis[nom]); continue
            sys.exit(f"paquet introuvable : {nom}")
        p = pris[nom] = paquets[nom]
        deps = ",".join(p.get(c, "") for c in ("Pre-Depends", "Depends"))
        for groupe in deps.split(","):
            choix = [re.sub(r"[ (:].*", "", a.strip()) for a in groupe.split("|") if a.strip()]
            if not choix: continue
            if any(c in pris or c in IGNORES for c in choix): continue
            bon = next((c for c in choix if c in paquets or c in fournis), None)
            if not bon: sys.exit(f"{nom} : aucune dependance possible parmi {choix}")
            a_voir.append(bon)

    print(f"# Paquets Debian trixie i386 du serveur X, snapshot {date}")
    print("# fabrique par outils/xorg-paquets.py ; <archive> <chemin> <sha256> <taille>")
    for nom in sorted(pris):
        p = pris[nom]
        print(p["_base"], p["Filename"], p["SHA256"], p["Size"])


main()
