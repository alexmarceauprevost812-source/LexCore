# LexCore

**Le cœur de LexOS** : un noyau écrit à partir de zéro, en C et en assembleur x86.

LexCore doit à terme se placer au centre de LexOS, entre le côté libre (programmes Linux) et le côté Windows, accessible par le Portail LexOS.

## État actuel : v0.11 (clavier québécois, accents partout)

Un programme C ordinaire compilé pour Linux avec `gcc -m32 -static` (glibc) démarre et tourne sur LexCore sans aucune modification : `printf`, `malloc`, `fopen`, `fscanf`, virgule flottante, etc. Ils peuvent aussi lancer d'autres programmes avec `fork`, `execve` et `waitpid` : `lsh`, un mini-shell Linux ordinaire, tourne sur LexCore. Et ils peuvent créer, écrire, renommer et supprimer des fichiers et des dossiers : le disque ext2 reste parfaitement sain aux yeux de `e2fsck`, l'outil officiel de Linux. Voir `linux/`.

Et surtout, **le vrai BusyBox** (le paquet officiel Debian i386, sans aucune modification) tourne sur LexCore : son shell `ash` avec les tubes, les redirections et les boucles, plus `ls`, `grep`, `sed`, `awk`, `vi`, `wc` et 270 autres outils Linux.

```
lexcore> sh -i
~ # cat /lexos/portail.txt | grep -i windows | tr a-z A-Z
COTE WINDOWS: LE VRAI WINDOWS, VIA LE GESTIONNAIRE DE DEMARRAGE OFFICIEL
~ # seq 1 1000 | grep 7 | wc -l
271
```

Le clavier parle français : disposition **canadienne-française (Québec)** par défaut, **AZERTY** ou **américaine** au choix (`clavier fr`, gardé sur le disque dans `/etc/clavier`). Touches mortes (`^` `¨` `` ` `` `´` `¸`), AltGr (`@` `\` `§` `€`…), Verr. Maj. Les caractères voyagent en **UTF-8**, comme sous Linux, et l'écran VGA les affiche.

![Accents tapés au clavier dans LexCore](docs/clavier-quebec.png)

La console est un vrai terminal Linux : mode ligne ou mode brut (`termios`), **Ctrl+C** qui arrête le programme au premier plan, flèches du clavier, séquences d'écran ANSI. L'éditeur **`vi`** de BusyBox fonctionne, et les programmes reçoivent des **signaux** (SIGINT, SIGTERM, SIGCHLD, SIGPIPE, SIGSEGV…) avec leurs gestionnaires, exactement comme sous Linux.

```
~ # sleep 30
^C
~ # echo code=$?
code=130
```

`make` télécharge BusyBox depuis deb.debian.org et vérifie son empreinte SHA-256 avant de le copier sur le disque (dans `externe/`, hors du dépôt).

| Pièce | Rôle | État |
|---|---|---|
| `src/boot.S` | Point d'entrée Multiboot, pile du noyau | ✅ |
| `src/console.c` | Écran texte VGA (séquences ANSI : couleurs, curseur, effacements) et port série COM1 | ✅ |
| `src/interruptions.c` | GDT, IDT, PIC, horloge 100 Hz, clavier | ✅ |
| `src/isr.S` | Entrées des 32 exceptions CPU et des 16 IRQ | ✅ |
| `src/pmm.c` | Pages physiques de 4 Ko (bitmap, jusqu'à 4 Go) | ✅ |
| `src/pages.c` | Pagination ; plan mémoire de Linux i386 (programmes en bas, noyau à 3 Go) | ✅ |
| `src/tas.c` | Tas du noyau : `kmalloc` / `kfree` | ✅ |
| `src/tache.c` | Tâches, ordonnanceur préemptif (tourniquet de 10 ms), sommeil | ✅ |
| `src/disque.c` | Pilote de disque ATA (IDE), lecture et écriture | ✅ |
| `src/fichiers.c` | Système de fichiers ext2 en lecture et écriture (le format de Linux) : créer, écrire, tronquer, renommer, supprimer, dossiers ; cache de blocs | ✅ |
| `src/descripteurs.c` | Descripteurs partagés entre processus : console, fichiers et **tubes** (`pipe`) | ✅ |
| `src/signaux.c` | **Signaux POSIX** : `sigaction`, `kill`, masques, cadre de pile identique à Linux, `sigreturn`, `SA_RESTART` | ✅ |
| `src/clavier.c` | **Clavier** PS/2 : Québec, AZERTY, américain ; touches mortes, AltGr, UTF-8 | ✅ |
| `src/terminal.c` | **Terminal** (tty) : `termios`, mode ligne / brut, Ctrl+C, groupes de processus au premier plan | ✅ |
| `src/temps.c` | Heure réelle (horloge CMOS du PC) pour dater les fichiers | ✅ |
| `src/entree.c` | Touches du clavier et du port série | ✅ |
| `src/shell.c` | `lexsh` : `aide`, `ls`, `cat`, `taches`, `mem`, `disque` | ✅ |
| `src/processus.c` | Chargeur ELF, pile de démarrage Linux (argc, argv, envp, auxv), anneau 3 | ✅ |
| `src/appels.c` | **Couche de compatibilité Linux** : ~100 appels système i386 (`fork`/`clone`, `execve`, `waitpid`/`wait4`, `pipe`, `dup2`, `fcntl`, `chdir`, `open`/`write`/`unlink`/`mkdir`/`rename`/`getdents64`, `brk`, `mmap2`, TLS, `uname`, `stat64`, horloge…) | ✅ |
| `programmes/` | Programmes LexCore d'essai : `bonjour`, `compte`, `crash` | ✅ |
| `linux/` | Programmes Linux ordinaires (gcc + glibc) : `salut`, `lire`, `args`, `famille`, `fichiers`, `tubes`, `signaux`, `lsh` (mini-shell) | ✅ |
| `src/noyau.c` | `kmain` : démarre chaque pièce et lance les essais | ✅ |

## Construire et lancer

Il faut Linux ou WSL (Debian) avec `gcc`, `gcc-multilib` (glibc 32 bits), `make`, `qemu-system-i386` et `mke2fs` (e2fsprogs), `curl` et `dpkg-deb` (pour récupérer BusyBox).
Le contenu du dossier `racine/` est copié sur le disque virtuel `build/disque.img`.

```sh
make        # construit build/lexcore.bin
make run    # ouvre LexCore dans QEMU
make test   # démarre sans écran, tape des commandes, puis vérifie le disque avec e2fsck
```

Depuis Windows (PowerShell) :

```powershell
.\lancer.ps1          # construit et ouvre QEMU
.\lancer.ps1 -Test    # test sans écran
```

## Feuille de route

1. ✅ Démarrage, écran, interruptions, horloge, clavier
2. ✅ Gestion de la mémoire (pages physiques, pagination, tas)
3. ✅ Multitâche (tâches noyau préemptives)
4. ✅ Disque et système de fichiers (ATA + ext2 en lecture et écriture, shell)
5. ✅ Programmes en mode utilisateur, appels système (les programmes de `programmes/` tournent aussi tels quels sous Linux)
6. 🟡 Couche de compatibilité Linux : programmes statiques glibc ✅, `fork`/`execve`/`waitpid` ✅, écriture sur disque ✅, tubes et dossier courant ✅, BusyBox ✅, terminal et signaux ✅, clavier français ✅ ; à venir : minuteries (`alarm`), bibliothèques dynamiques, threads
7. ⬜ Intégration au Portail LexOS (côté Windows via Proton/Wine, dual-boot avec Secure Boot)
8. ⬜ Habillage LexOS-pro
