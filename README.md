# LexCore

**Le cœur de LexOS** : un noyau écrit à partir de zéro, en C et en assembleur x86.

LexCore doit à terme se placer au centre de LexOS, entre le côté libre (programmes Linux) et le côté Windows, accessible par le Portail LexOS.

## État actuel : v0.5 (les vrais programmes)

| Pièce | Rôle | État |
|---|---|---|
| `src/boot.S` | Point d'entrée Multiboot, pile du noyau | ✅ |
| `src/console.c` | Écran texte VGA et port série COM1 | ✅ |
| `src/interruptions.c` | GDT, IDT, PIC, horloge 100 Hz, clavier | ✅ |
| `src/isr.S` | Entrées des 32 exceptions CPU et des 16 IRQ | ✅ |
| `src/pmm.c` | Pages physiques de 4 Ko (bitmap, jusqu'à 4 Go) | ✅ |
| `src/pages.c` | Pagination : mémoire virtuelle | ✅ |
| `src/tas.c` | Tas du noyau : `kmalloc` / `kfree` | ✅ |
| `src/tache.c` | Tâches, ordonnanceur préemptif (tourniquet de 10 ms), sommeil | ✅ |
| `src/disque.c` | Pilote de disque ATA (IDE), lecture et écriture | ✅ |
| `src/fichiers.c` | Système de fichiers ext2, en lecture (le format de Linux) | ✅ |
| `src/entree.c` | Touches du clavier et du port série | ✅ |
| `src/shell.c` | `lexsh` : `aide`, `ls`, `cat`, `taches`, `mem`, `disque` | ✅ |
| `src/processus.c` | Chargeur ELF : un espace mémoire isolé par programme, anneau 3 | ✅ |
| `src/appels.c` | Appels système `int $0x80` **aux numéros Linux** : `exit`, `read`, `write`, `getpid`, `nanosleep`, `sched_yield` | ✅ |
| `programmes/` | Programmes d'essai : `bonjour`, `compte`, `crash` (copiés dans `/bin`) | ✅ |
| `src/noyau.c` | `kmain` : démarre chaque pièce et lance les essais | ✅ |

## Construire et lancer

Il faut Linux ou WSL (Debian) avec `gcc`, `make`, `qemu-system-i386` et `mke2fs` (e2fsprogs).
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
6. ⬜ Couche de compatibilité Linux (appels système Linux)
7. ⬜ Intégration au Portail LexOS (côté Windows via Proton/Wine, dual-boot avec Secure Boot)
8. ⬜ Habillage LexOS-pro
