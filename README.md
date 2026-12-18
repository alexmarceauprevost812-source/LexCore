# LexCore

**Le cœur de LexOS** : un noyau écrit à partir de zéro, en C et en assembleur x86.

LexCore doit à terme se placer au centre de LexOS, entre le côté libre (programmes Linux) et le côté Windows, accessible par le Portail LexOS.

## État actuel : v0.7 (les programmes lancent des programmes)

Un programme C ordinaire compilé pour Linux avec `gcc -m32 -static` (glibc) démarre et tourne sur LexCore sans aucune modification : `printf`, `malloc`, `fopen`, `fscanf`, virgule flottante, etc. Ils peuvent aussi lancer d'autres programmes avec `fork`, `execve` et `waitpid` : `lsh`, un mini-shell Linux ordinaire, tourne sur LexCore. Voir `linux/`.

| Pièce | Rôle | État |
|---|---|---|
| `src/boot.S` | Point d'entrée Multiboot, pile du noyau | ✅ |
| `src/console.c` | Écran texte VGA et port série COM1 | ✅ |
| `src/interruptions.c` | GDT, IDT, PIC, horloge 100 Hz, clavier | ✅ |
| `src/isr.S` | Entrées des 32 exceptions CPU et des 16 IRQ | ✅ |
| `src/pmm.c` | Pages physiques de 4 Ko (bitmap, jusqu'à 4 Go) | ✅ |
| `src/pages.c` | Pagination ; plan mémoire de Linux i386 (programmes en bas, noyau à 3 Go) | ✅ |
| `src/tas.c` | Tas du noyau : `kmalloc` / `kfree` | ✅ |
| `src/tache.c` | Tâches, ordonnanceur préemptif (tourniquet de 10 ms), sommeil | ✅ |
| `src/disque.c` | Pilote de disque ATA (IDE), lecture et écriture | ✅ |
| `src/fichiers.c` | Système de fichiers ext2, en lecture (le format de Linux) | ✅ |
| `src/entree.c` | Touches du clavier et du port série | ✅ |
| `src/shell.c` | `lexsh` : `aide`, `ls`, `cat`, `taches`, `mem`, `disque` | ✅ |
| `src/processus.c` | Chargeur ELF, pile de démarrage Linux (argc, argv, envp, auxv), anneau 3 | ✅ |
| `src/appels.c` | **Couche de compatibilité Linux** : ~55 appels système i386 (`fork`/`clone`, `execve`, `waitpid`/`wait4`, fichiers, `brk`, `mmap2`, TLS, `uname`, `stat64`, horloge…) | ✅ |
| `programmes/` | Programmes LexCore d'essai : `bonjour`, `compte`, `crash` | ✅ |
| `linux/` | Programmes Linux ordinaires (gcc + glibc) : `salut`, `lire`, `args`, `famille`, `lsh` (mini-shell) | ✅ |
| `src/noyau.c` | `kmain` : démarre chaque pièce et lance les essais | ✅ |

## Construire et lancer

Il faut Linux ou WSL (Debian) avec `gcc`, `gcc-multilib` (glibc 32 bits), `make`, `qemu-system-i386` et `mke2fs` (e2fsprogs).
Le contenu du dossier `racine/` est copié sur le disque virtuel `build/disque.img`.

```sh
make        # construit build/lexcore.bin
make run    # ouvre LexCore dans QEMU
make test   # démarre 4 s sans écran et montre la sortie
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
4. ✅ Disque et système de fichiers (ATA + ext2 en lecture, shell)
5. ✅ Programmes en mode utilisateur, appels système (les programmes de `programmes/` tournent aussi tels quels sous Linux)
6. 🟡 Couche de compatibilité Linux : programmes statiques glibc ✅, `fork`/`execve`/`waitpid` ✅ ; à venir : écriture sur disque, tubes (`pipe`), signaux, bibliothèques dynamiques, threads
7. ⬜ Intégration au Portail LexOS (côté Windows via Proton/Wine, dual-boot avec Secure Boot)
8. ⬜ Habillage LexOS-pro
