# LexCore

[![Essais](https://github.com/alexmarceauprevost812-source/LexCore/actions/workflows/essais.yml/badge.svg?branch=main)](https://github.com/alexmarceauprevost812-source/LexCore/actions/workflows/essais.yml)

<p align="center"><img src="docs/logo.webp" alt="Logo de LexCore : le manchot Tux et un document .exe" width="320"></p>

> Projet signé **Alex Marceau Prevost**, construit avec **Claude**.
>
> Le logo reprend Tux, le manchot de Linux, dessiné par Larry Ewing (lewing@isc.tamu.edu) avec The GIMP. Il ne contient aucune marque de Microsoft.

**Le cœur de LexOS** : un noyau écrit à partir de zéro, en C et en assembleur x86.

LexCore est **un seul noyau avec deux mondes** : il fait rouler les programmes Linux *et* les programmes Windows, directement, sans redémarrer et sans machine virtuelle. Le **Portail LexOS** est une pièce du noyau : il regarde chaque programme lancé et l'envoie au bon monde.

## Architecture du Portail

```
                 lexcore> programme            (lexsh, sh, execve...)
                              |
                    +---------v----------+
                    |  Portail (noyau)   |   lit les premiers octets du fichier
                    +----+----------+----+
          0x7F "ELF"     |          |     "MZ" ... "PE\0\0"
                +--------v---+  +---v-------------+
                | monde Linux|  | monde Windows   |
                | int 0x80   |  | int 0x81        |
                | appels     |  | kernel32 recree |
                | Linux i386 |  | par LexCore     |
                +--------+---+  +---+-------------+
                         |          |
                    +----v----------v----+
                    |  LexCore : memoire, taches, disque ext2,
                    |  terminal, signaux, clavier           |
                    +--------------------------------------+
```

- **Monde Linux** : les programmes ELF 32 bits (glibc statique, BusyBox) parlent au noyau par `int 0x80`, avec les numéros d'appels de Linux.
- **Monde Windows** : les `.exe` (format PE 32 bits) sont chargés par `src/portail.c`. Leurs appels à `kernel32.dll` arrivent sur des petits « ponts » qui entrent dans le noyau par `int 0x81`. LexCore recrée lui-même quelques fonctions de kernel32, sans aucun code de Microsoft : c'est le « portail natif », rapide mais limité. Quand Wine (un programme Linux) est installé, le Portail lui envoie les `.exe` automatiquement, pour des milliers d'applications.
- **Règle d'or : aucun code ni fichier provenant de Microsoft.** Tout le côté Windows est soit réécrit pour LexCore à partir de la documentation publique (format PE, comportement des fonctions), soit fourni par Wine sous sa licence (LGPL : avis de droits d'auteur conservés, code source indiqué). Les `.exe` d'essai sont compilés par mingw-w64, un projet libre. Pas de DLL copiée de Windows, pas de code désassemblé.
- **Jeux avec anti-triche** (Battlefield, Call of Duty) : honnêtement, ils risquent de ne jamais marcher, même sous Linux avec Proton. LexCore ne cherchera pas à contourner un anti-triche.

## État actuel : v0.64 (une page en lecture seule l'est pour vrai)

**Un trou dans le noyau est bouché.** Une relecture de sécurité, faite par une autre session de Claude, l'a trouvé et l'a prouvé avec un petit programme ; il est réparé ici, et la preuve reste dans la batterie.

**Le trou.** Un programme ouvre un fichier *en lecture seule*, puis le pose dans sa mémoire (`mmap`, partagé). Il pouvait quand même le changer, de deux façons :
- en écrivant lui-même dans la page : le noyau la marquait « écriture permise » ;
- en demandant au noyau d'y écrire à sa place (`read()` vers cette page) : le noyau vérifiait que la page existait, pas qu'on avait le droit d'y écrire.

Et comme une page partagée retourne sur le disque, **un programme sans le droit d'écrire pouvait changer un fichier du disque.**

**La réparation.**
- `src/partage.c` : la page d'un fichier ouvert sans écriture est posée sans le droit d'écrire.
- `src/pages.c` : `pages_utilisateur_valide` exige maintenant le droit d'écrire. C'est la vérification **par défaut** : un endroit du noyau qu'on oublierait refuse, au lieu de laisser passer. `pages_utilisateur_lisible` est la version douce, pour les seuls appels où le noyau ne fait que lire la mémoire du programme (`write`, `writev`, `sendto`, `sendmsg`, les noms de fichiers).

**Essais :** `/bin/partage` roule à chaque démarrage de `make test` et fait cinq vérifications de plus : on lit la page ; y écrire donne SIGSEGV et rien ne change ; `read()` vers la page est refusé (EFAULT) ; `write()` depuis la page reste permis ; le fichier sur le disque est intact. Les vrais programmes Windows (`make test-wine`) et les deux endurances passent avec la règle plus sévère.

**Contre-épreuves :** deux noyaux cassés exprès. La page remise en écriture : quatre vérifications tombent, dont « le fichier sur le disque est intact ». Le noyau qui écrit sans regarder le droit : trois tombent.

**Limites honnêtes :**
- « `write()` depuis la page reste permis » n'a pas de contre-épreuve à elle ;
- `mprotect` ne fait toujours rien : la page d'un fichier ouvert *en écriture* reste écrivable même demandée en lecture seule ;
- le processeur laisse encore le noyau écrire partout (le bit WP n'est pas mis) : la protection repose sur la vérification faite avant chaque copie. Le faire respecter par le processeur lui-même est le prochain travail (« la soudure ») ;
- une course entre deux fils du même programme (l'un enlève la page pendant que le noyau y copie) n'est pas éprouvée ;
- la même relecture a noté d'autres points, pas encore corrigés : une copie de texte sans limite dans le noyau, le serveur X lancé sans clé d'accès, ses journaux dans `/tmp`. Une deuxième faille annoncée (une panique du noyau) a été vérifiée : elle était fausse, le noyau répond EFAULT.

**Après la v0.64 : deux réparations, sans changer le numéro.**

*L'Atelier refuse un chemin trop long* (`bureau/atelier.c`). Pour préparer un fichier, l'Atelier collait `.neuf` au bout d'un chemin sans regarder s'il restait de la place. Il mesure maintenant avant, et n'écrit rien si le chemin ne tient pas. C'est Bébitre, l'outil d'Alex qui relit le code, qui a montré la ligne. Limite : le cas du chemin trop long lui-même n'a pas été joué.

*Le pilote de secours du disque attend en vraies secondes* (`src/disque.c`). C'est le vieux pilote (ATA PIO), celui qui sert quand le PC n'a pas de carte AHCI. Pour savoir si le disque avait fini, il le regardait un million de fois, puis abandonnait. Sur une machine simulée, un million de regards passent en une fraction de seconde : un disque qui prend juste un peu de temps à vider sa mémoire se faisait traiter de disque en panne, et `fsync` répondait par une erreur. GitHub est tombé là une fois (« enfant 2 : etat 400 » dans `make test-pio`). Le pilote donne maintenant 30 vraies secondes, comptées à l'horloge du processeur ; c'est ce que la norme ATA laisse à une commande. Si l'horloge n'a pas pu être mesurée, il retombe sur un compte de regards, trente fois plus long qu'avant.

*Une fenêtre ne s'ouvre plus sous le dock ni plus bas que l'écran, et ne lance plus d'éclair orange en fermant* (`bureau/fenetres.c`). C'est Alex qui l'a vu, en filmant LexOS dans la machine virtuelle : il avait ouvert le terminal avant Fichiers. Les fenêtres s'ouvrent en escalier, chacune 30 points plus à droite et plus bas ; la deuxième passait sous le dock et dépassait le bas de l'écran de 6 points. Elle glisse maintenant pour rester dans la place libre. Les essais ouvraient Fichiers en premier et ne pouvaient pas le voir. Et le cadre d'une fenêtre avait un fond orange plein, qu'on apercevait un instant quand le programme retirait sa fenêtre : il ne peint plus que sa barre de titre et ses trois bords. Mesuré sur la photo de l'essai : la deuxième fenêtre de Fichiers va de 60 à 947 en largeur (le dock commence à 948) et finit à 767, la dernière ligne de l'écran. Les clics de cette deuxième fenêtre ont été recalculés dans `outils/test-fichiers.sh` et `outils/photo-fichiers.py`. Les six essais du bureau passent sur le banc rapide (15, 46, 22, 21, 23 et 30). Limites : l'éclair orange n'a pas d'essai, il se juge à l'œil ; pas de contre-épreuve avec l'ancien gestionnaire de fenêtres ; une fenêtre plus grande que la place libre dépasse encore, elle n'est pas rapetissée.

*L'essai des signaux ne se trompe plus lui-même sur une machine très lente* (`linux/signaux.c`). L'endurance de GitHub est tombée deux fois : le 26 décembre sur la sieste de 10 ms (49 ms de retard au pire, limite 25), le 27 sur « SA_RESTART : read() reprend après le gestionnaire ». Pour le second, l'essai avait une course à lui : il lançait l'enfant qui envoie le signal 30 ms plus tard, et remettait son compteur à zéro seulement après ; si la machine gelait plus de 30 ms entre les deux, le signal était noté puis effacé. La remise à zéro se fait maintenant avant, et l'essai dit ses trois chiffres quand il tombe. Rien n'est adouci : il vérifie les mêmes trois choses. Limites : rien ne prouve que c'est bien cette course qui a fait tomber le 27, l'ancien essai ne disait pas ses chiffres ; et la sieste en retard n'est pas expliquée (sur 62 passages : 54 fois 10 ms, 7 fois 20 ms, une fois 49 ms), la machine de GitHub qui gèle ou le noyau qui fait attendre, on ne sait pas encore.

*Fichiers est dans le dock du côté Linux* (`bureau/dock-linux.conf`), en deuxième, sous Terminal : c'est le premier pas pour amener du côté Linux les outils de LexOS Pro, un à la fois. Le dock a maintenant 5 applications ; comme il est centré, toutes ses tuiles ont monté de 30 points, et les essais qui cliquent dessus ont été recalculés (`outils/test-dock.sh`, `photo-dock.py`, `test-x.sh`, `photo-x.py`, `test-terminal.sh`), avec une vérification de plus : le dessin orange de Fichiers. Un calcul avait été oublié au premier passage (la bande que `photo-x.py` ignore sous la souris) : deux lignes sont tombées, la mesure sur les photos a montré la tuile à sa nouvelle place, et la bande a monté elle aussi, sans s'élargir. Les six essais du bureau passent sur le banc rapide (15, 46, 22, 21, 23 et 30).

*La Capture d'écran marche des deux côtés* (`bureau/capture.c`). Du côté Linux, Impr. écran (ou Ctrl+Alt+P) et une nouvelle tuile du bureau, Capture, prennent la photo ; elle arrive dans `/root/Images`, et un petit message le dit tout de suite de ce côté-là, entre les tuiles et la barre « chercher » (`lexos-message -ici`, avec un dessin au trait). Du côté Wine, rien ne change : la photo va sur le bureau, et les autres messages attendent toujours qu'on revienne. En l'essayant, une vraie panne est sortie : *la touche Impr. écran ne marchait pas du tout sur LexCore*. La cause : au démarrage, le serveur X montre un plan du clavier qui n'est pas celui de `xorg.conf`, jusqu'à la première touche ; Impr. écran y porte le numéro que la flèche du haut a ensuite, et `lexos-capture` retenait ce mauvais numéro. Deux réparations : `lexos-bureau` pose le vrai plan du clavier au départ (`setxkbmap`), et `lexos-capture` reprend ses touches quand le plan change. `outils/test-ecran.sh` a trois vérifications de plus (la 9e tuile, le message, les deux photos dans Images et aucune du côté Wine) : 33 sur le banc rapide, les cinq autres essais inchangés. Contre-épreuve : avec l'ancienne Capture, deux vérifications tombent. Limites honnêtes : la photo d'une seule fenêtre (Alt+Impr. écran) n'a pas d'essai ; les deux secondes avant que le vrai plan du clavier soit posé restent, une Impr. écran dans ce court moment est perdue ; rien de cela n'a encore tourné à la vitesse de GitHub ni sur un vrai PC.

**La preuve.** Un banc qui retarde le vidage du disque du côté de la machine hôte. Ancien noyau : à 300 ms de retard, le même message que GitHub ; à 1,5 s, 10 lignes tombent ; à 4 s, 17. Noyau réparé : aucune, à 0, 300, 1 500 et 4 000 ms. La commande exacte de GitHub passe ici, et GitHub est vert.

**Limites honnêtes :**
- un disque vraiment mort fait maintenant attendre 30 secondes, au lieu d'une fraction de seconde ;
- le banc du disque lent n'est pas dans le dépôt : ce n'est pas encore un essai permanent ;
- le pilote AHCI compte encore certaines attentes en tours (`src/ahci.c`) : pas touché ;
- trois hoquets sont arrivés une seule fois chacun pendant ces batteries, et le passage suivant était vert ; aucun essai n'a été adouci pour eux : une sieste de 10 ms en retard de 29 ms (limite : 25), pas expliquée ; le bureau jamais venu dans l'essai de la souris, très probablement parce qu'un autre gros essai tournait en même temps ; la première lettre tapée juste après « LexCore est pret » perdue dans `test-lent`, avec une piste dans le noyau, pas prouvée ;
- après ces deux réparations, les essais du serveur X au complet et les deux endurances n'ont pas été refaits ici ; `make test` l'a été ici et sur GitHub, `make test-wine` sur GitHub seulement, et l'essai du bureau Wine sur le banc rapide.

## v0.63 (le bureau du côté Wine, et l'Atelier)

**Le côté Wine a maintenant un vrai bureau.** Ces morceaux ont été écrits par Alex avec une autre session de Claude, sur un Linux ordinaire ; ils ont été relus ici, compilés à part, puis essayés un à un sur LexCore avant d'être placés.

![L'Atelier, ouvert par son bouton en bas à gauche](docs/v0.63-atelier.png)

- **L'Atelier** (`bureau/atelier.c`) : un bouton en bas à gauche ouvre un classeur. Dedans : les fichiers du bureau et les applications au même endroit, des notes rapides, une liste « à faire », une calculatrice, une minuterie, un calendrier et le système en direct. Les notes et la liste sont gardées en texte simple dans `/home/wine/Atelier`.
- **Les Paramètres** (`bureau/parametres.c`) : douze catégories, une recherche, un profil. Ce que LexCore ne sait pas encore faire (Wi-Fi, Bluetooth, son, imprimantes) est en gris, marqué « Pas encore dans LexCore ».
- **Le verrou** (`bureau/veille.c`, `bureau/verrou.h`) : Ctrl+Alt+V verrouille, il faut un code pour revenir. Le code n'est jamais écrit : le fichier garde un sel et une empreinte SHA-256, lisibles par root seul.
- **La corbeille** (`bureau/corbeille.c`) : on y jette un fichier en tirant son icône dessus. « Ramener » le remet sur le bureau ; « Vider » demande un deuxième clic.
- **Les captures d'écran** (`bureau/capture.c`) : Ctrl+Alt+P, et l'image PNG arrive sur le bureau.
- **Les messages** (`bureau/message.c`) glissent en bas à droite et repartent seuls.
- **Alt+Tab**, **quatre bureaux** (Ctrl+Alt+1 à 4), l'aperçu des fenêtres au-dessus de la barre, une visionneuse d'images, les icônes du bureau, l'écran de veille et le Magasin (vide pour l'instant : aucun programme d'un tiers n'est dans ce dépôt).

![Les Paramètres](docs/v0.63-parametres.png)

![Un message en bas à droite, puis l'écran verrouillé](docs/v0.63-bureau-verrou.png)

**Ce que la relecture a changé.** Les programmes du bureau roulent en root et écrivent dans `/home/wine`, le dossier d'un utilisateur ordinaire. Un lien posé là d'avance aurait pu leur faire écrire ailleurs. D'où `bureau/sur.h` (créer un fichier neuf sans suivre un lien, reconnaître un vrai dossier) et une vérification de plus dans `bureau/lire.h`, parce que LexCore ignore encore `O_NOFOLLOW`. Un nom de fond d'écran avec un saut de ligne est refusé.

**Ce que les essais ont attrapé avant l'envoi.** Deux fois, le fond d'écran a disparu des deux côtés. La cause, en une phrase : un programme qui se branche au serveur X puis s'en débranche alors qu'il est seul le fait repartir à neuf. C'était `lexos-parametres -appliquer` lancé trop tôt, puis l'Atelier qui lisait la taille de l'écran. Les deux gardent maintenant leur passage (`RetainPermanent`), et le premier est lancé après les autres.

**Essais :** `outils/test-bureau-wine.sh`, dans `make test-x`, fait 23 vérifications sur LexCore : jeter, ramener, vider en deux clics ; un message qui paraît puis repart ; une capture en vrai PNG, à l'utilisateur `wine` ; l'Atelier qui s'ouvre, une note et une chose à faire relues sur le disque ; **deux liens piégés posés d'avance, qui ne sont pas suivis** ; le code du verrou (fichier lisible par root seul, sans le code dedans) ; Alt+Tab ; un deuxième bureau ; l'écran verrouillé, un mauvais code refusé, le bon accepté. Les clics de `test-x.sh` et de `test-wine.sh` ont été recalculés : la barre garde une place à gauche pour l'Atelier.

**Contre-épreuves :** onze copies cassées exprès, et chacune fait tomber l'essai : l'Atelier qui suit les liens (le fichier visé est écrasé), Ramener et le dépôt sur la corbeille qui ne font rien, Vider qui efface au premier clic, le message qui ne repart pas, la capture laissée à root, la note jamais écrite, le fichier du verrou lisible par tous, le verrou qui accepte n'importe quel code, le deuxième bureau qui ne change rien, Alt+Tab muet. La première version de la contre-épreuve des liens ne cassait que `sur.h` et l'essai restait vert : l'Atelier enlève aussi le lien lui-même. Il a fallu casser les deux protections pour la voir tomber.

**Limites honnêtes :**
- pas encore essayés sur LexCore même : changer le fond d'écran par les Paramètres, la visionneuse d'images, l'aperçu des fenêtres, l'animation de la veille, la souris pour gaucher. Ils ont été essayés sur un Linux ordinaire seulement ;
- **une fenêtre reste ouverte** pour un programme piégé : le court instant entre la vérification d'un dossier et l'écriture. La fermer pour de bon demande au noyau `O_NOFOLLOW`, un `O_EXCL` qui refuse tout lien, et les appels « à partir du dossier déjà ouvert ». C'est dans la soudure ;
- le verrou arrête quelqu'un qui passe : il n'arrête ni un redémarrage, ni un programme de root. Code oublié : redémarrer, puis effacer `/etc/lexos/verrou` ;
- le Magasin n'installe encore rien ; LEXOS·CODEX et ia-system y sont marqués « Bientôt » ;
- le nom du profil est celui d'Alex au départ ; il se change dans Comptes ;
- la couleur orange est encore écrite dans les fichiers des deux côtés.

## v0.62 (Fichiers, du côté Linux)

**Le côté Linux a maintenant son gestionnaire de fichiers**, la page « Fichiers » de lexOS-2.0, redessinée en C (`bureau/fichiers.c`). Sa tuile est sur le bureau, et « fic » dans Chercher l'ouvre.

![Fichiers : la liste, puis la vue en icônes](docs/v0.62-fichiers.png)

- **Rien n'est effacé pour de bon sans qu'on le demande** : Supprimer met à la corbeille (`~/.local/share/Trash`, rangée comme sous les autres Linux, avec une fiche qui dit d'où vient le fichier et quand). Restaurer le remet à sa place. Seul « Vider la corbeille » efface, après une question où c'est Annuler qui est choisi d'avance.
- **Copier, couper, coller** : au même endroit, la copie s'appelle « photo (2).png ». Si le nom existe déjà ailleurs, une question : garder les deux, remplacer (l'ancien va à la corbeille) ou annuler. Une grosse copie se fait dans un processus à part : la fenêtre continue de répondre.
- **Deux vues**, en liste (nom, taille, date) ou en icônes. Une icône dit le type du fichier : la couleur donne la famille, la bande son extension.
- **En haut** : le dossier d'avant, le dossier parent, le chemin (on peut l'écrire, Ctrl+L), chercher dans le dossier (Ctrl+F), et les dossiers de tous les jours. `/root` a maintenant Documents, Images, Musique et Téléchargements.
- **Au clavier** : les flèches, Entrée, Retour arrière, Suppr, F2 (renommer), F5, Ctrl+C, X, V, N (nouveau dossier), H (fichiers cachés), et une lettre saute au premier nom qui commence par elle.
- **Ouvrir** : un dossier, on y entre ; un programme se lance ; un texte s'ouvre dans l'éditeur.

**Essais :** `outils/test-fichiers.sh`, dans `make test-x`, ouvre Fichiers par Chercher, jette un fichier, crée un dossier, copie, renomme, change de vue, puis ouvre la corbeille, restaure, répond Annuler et vide. Ce qui est sur le disque est relu après chaque geste, et cinq photos sont vérifiées.

**Contre-épreuves :** dix copies cassées exprès : Supprimer qui efface au lieu de jeter, la fiche sans le chemin, Restaurer qui ne remet rien, Entrée qui vide la corbeille, Vider qui ne vide rien, la copie mal nommée, Renommer et Nouveau dossier qui ne font rien, la vue qui ne change pas, et « Tout effacer » choisi d'avance. Chacune fait tomber l'essai.

**Limites honnêtes :**
- Fichiers n'est pas encore dans le dock du côté Linux, seulement sur le bureau et dans Chercher ;
- la tuile « horloge » du bureau lui a laissé sa place (l'horloge reste dans le dock et dans Chercher) ;
- pas de glisser-déposer, pas de choix de plusieurs fichiers à la fois, pas d'aperçu des images ;
- un fichier d'un autre disque que la corbeille ne peut pas encore être jeté ;
- les autres types de fichiers (images, musique, PDF) n'ont pas encore de programme pour les ouvrir ;
- une deuxième fenêtre s'ouvre 30 points plus loin et peut dépasser sous le dock : c'est le gestionnaire de fenêtres, à corriger à part.

**Les essais de la v0.61 sur GitHub sont tombés, et la cause n'est pas encore connue.** Là-bas, le terminal LexOS Pro s'est figé juste après son ouverture, et Ctrl+Alt+L n'a pas suivi ; ici, tout passe, même sur une machine ralentie exprès. Plutôt que de deviner, cet envoi emporte des instruments : `outils/clavier-serie.sh` note l'heure de chaque pas et dit quand QEMU ne répond plus, et GitHub garde les photos du terminal et du serveur X. Par précaution, le terminal retient aussi le clavier entre Ctrl+B et la touche qui suit (`bureau/pro-terminal.c`) ; sans contre-épreuve, puisque la perte n'a jamais pu être refaite ici.

**La cause, trouvée après l'envoi des v0.62 à v0.64, qui est tombé au même endroit.** Ce n'était pas LexOS : c'était l'essai. GitHub lance `make test ATTENTE=240`, et `make` passe ce réglage à tous les scripts ; ceux du terminal, de Fichiers et du bureau Wine lisaient par accident une variable du même nom pour leur pause entre deux touches, 3 secondes d'ordinaire. À 240 secondes par touche, l'essai dépassait sa limite de 20 minutes, QEMU était coupé en plein milieu, et tout ce qui suivait lisait du vide. Ce sont les instruments qui l'ont montré : le fichier des heures de chaque pas affichait `PAUSE=240`. La pause a maintenant son nom à elle, `PAUSE_TOUCHES`. La leçon : les batteries d'ici lançaient les essais sans le réglage de GitHub, alors l'erreur ne pouvait se voir que là-bas ; la commande exacte de GitHub, `make test ATTENTE=240 DUREE=600`, passe désormais ici avant un envoi (52 minutes, tout est juste). L'échec n'a pas été refait ici avant la réparation : sa preuve est le journal de GitHub.

**Et une deuxième cause, cachée derrière la première : celle-là était un vrai bogue de LexOS.** Une fois les pauses réparées, GitHub n'a plus fait tomber qu'une ligne : après un aller-retour par Ctrl+Alt+L, le clavier ne revenait pas au terminal LexOS Pro. Le terminal loge un vrai terminal dans chaque volet, et lui passe le clavier quand le gestionnaire de fenêtres le lui donne ; mais il ne comptait que le cas ordinaire. Or après Ctrl+Alt+L, le clavier lui est rendu pendant que la touche est encore tenue, ou à l'instant où elle est lâchée : deux cas qu'il laissait passer, et les lettres restaient à la porte. Sur une machine lente, la touche est déjà lâchée quand le clavier arrive, et tout passe : c'est pourquoi les essais d'ici, lents, n'ont jamais rien vu, alors qu'un vrai PC, rapide, l'aurait montré à chaque fois. Refait ici sur un banc rapide (KVM) : six allers-retours, puis une commande tapée à chaque fois ; 0 sur 6 arrivaient avant, 6 sur 6 après (`bureau/pro-terminal.c`, une condition). La leçon : un essai lent ne prouve rien pour une machine rapide ; l'essai du serveur X devra aussi passer sur le banc rapide.

## v0.61 (le terminal LexOS Pro, du côté Linux)

**Terminal, du côté Linux, ouvre maintenant LexOS Pro Terminal**, le terminal de lexOS-2.0, l'autre système d'Alex. L'original est une page web posée sur Debian ; celui-ci est redessiné en C (`bureau/pro-terminal.c`), et un vrai xterm roule dans chaque volet. Le terminal du côté Wine (`lexterm`) ne change pas.

![LexOS Pro Terminal : trois volets la nuit, puis les couleurs de jour et le menu Paramètres](docs/v0.61-terminal.png)

- **Des onglets et des volets** : un onglet se divise à droite ou en bas, et on tire le trait entre deux volets. Un volet neuf part dans le dossier de celui qu'on divise.
- **Les touches de l'original** : Ctrl+B, puis D (diviser à droite), B (en bas), X (fermer), Z (plein écran), O ou une flèche (un autre volet), T (un onglet), N, P ou un chiffre (changer d'onglet), ? (l'aide). Sans préfixe : Ctrl+Maj+C et Ctrl+Maj+V, Ctrl+PgUp et Ctrl+PgDn.
- **Paramètres** : les couleurs de jour, de nuit, ou selon l'heure (jour de 7 h à 19 h), et sept tailles de texte (aussi Ctrl+=, Ctrl+-, Ctrl+0 et Ctrl+roulette). Tout change en marche, même le texte déjà écrit, et c'est gardé dans `~/.config/lexos/pro-terminal`.
- **L'invite de LexOS Pro** : `╭──(root)─[~]`, puis `╰─(lexos)──➜`. Après une erreur, la flèche est rouge et le code est écrit ; une commande inconnue est dite en français. Tout ça est dans `/etc/lexos/pro-shell`.
- **Un petit bateau** avance dans l'en-tête d'un volet pendant qu'une commande travaille.

**Essais :** `outils/test-terminal.sh`, dans `make test-x`, ouvre le terminal par le dock, divise, change de volet au clavier puis à la souris, tire le trait, passe au jour, grossit le texte, ouvre un onglet et ferme tout. Chaque volet écrit un fichier à son nom, ce qui prouve où le clavier est allé ; `stty size` donne ses colonnes ; huit vérifications lisent les photos. À la fin, il ne reste ni fenêtre, ni shell.

**Contre-épreuves :** dix copies cassées exprès : le volet neuf qui part dans la maison, la flèche qui ne change pas de volet, le clic non plus, le bateau absent, le trait qui ne se tire pas, la taille qui ne change que dans les réglages, les couleurs aussi, le volet terminé qui reste, le menu qui ne se referme pas, et l'erreur jamais dite. Les dix font tomber l'essai. Le menu passait d'abord au vert : le point regardé ne prouvait rien, il a été changé.

**Limites honnêtes :**
- le bouton « Outils d'audit » de l'original n'est pas là : LexCore n'a ni ces outils, ni le réseau ;
- le shell est celui de BusyBox, pas bash : pas de couleurs pendant qu'on tape, et pas de « terminé (N s) » après une longue commande ;
- Ctrl+C arrête toujours la commande, même s'il y a du texte choisi (l'original le copie) ;
- quand un volet rétrécit, les lignes déjà écrites sont coupées, pas repliées ;
- neuf onglets au plus, 32 volets par onglet ;
- `ps` et `top` ne marchent pas encore : LexCore ne donne pas la liste des processus dans `/proc`.

## v0.60 (des icônes vivantes, du côté Wine)

**La souris passe sur Fichiers, et le dossier s'ouvre ; elle part, il se referme.** L'icône et son animation sont d'Alex, faites avec son outil 3-2-1-action. Ça marche dans les favoris et dans le menu, à la souris comme aux flèches du clavier.

![Fichiers ouvert dans le menu, puis fermé et ouvert dans les favoris](docs/v0.60-icones.png)

- **Une animation est une bande** : `<nom>-anime.pam`, jusqu'à 16 images carrées côte à côte, de fermée à ouverte, dans `bureau/icones/`. On ajoute le fichier, et l'icône bouge : pas une ligne de code à changer (`bureau/vie.h`).
- **Les icônes sans bande** ont la projection de l'horloge : une lentille s'allume dessous et les soulève.
- Le mouvement dure 0,42 seconde. Seule l'icône visée bouge, et le menu ne redessine que son carré ; quand rien ne bouge, aucune image n'est dessinée.
- Les icônes des favoris passent de 30 à 38 points, pour qu'on voie les feuilles.
- **Un défaut corrigé** : la souris collée au bord droit, les favoris sortaient et rentraient sans arrêt, deux fois par seconde. Ils restent maintenant sortis (`au_bord`, dans `bureau/favoris.c`).
- **LexOS dans VirtualBox en une commande**, sous Windows, une fois l'ISO construite (`make iso-cle`) : `powershell -ExecutionPolicy Bypass -File outils/essayer-vm.ps1`. Le script crée la machine « LexOS » et la démarre ; il ne touche à aucune autre.

**Essais :** `make test-x` ralentit le mouvement (`LEXOS_VIE`), puis compare l'écran avec les images d'Alex, point par point : fermée, en chemin, ouverte, refermée. Il vérifie aussi que les autres icônes du menu ne bougent pas, et que Terminal est soulevé de 4 points avec sa lentille allumée. La souris collée au bord, 12 photos en 2,4 secondes montrent les favoris bien sortis. Un défaut des essais est réparé aussi : ils lisaient parfois le journal de l'essai d'avant et tapaient au clavier avant que LexCore soit prêt.

**Contre-épreuves :** sept copies cassées exprès : l'icône figée dans les favoris, puis dans le menu, celle qui ne se referme plus, celle qui saute d'un coup à la fin, la projection qui ne soulève rien, tout le menu qui bouge ensemble, et les favoris qui dansent au bord de l'écran. Les sept font tomber l'essai, au bon endroit.

**Limites honnêtes :**
- une seule icône a sa propre animation pour l'instant : Fichiers ;
- la barre des tâches et le côté Linux ne bougent pas encore ;
- l'essai regarde un moment du trajet, pas chacune des 16 images ;
- dans VirtualBox, le démarrage, l'heure et Ctrl+Alt+L ont été essayés avec cette commande, pas encore la souris ; l'ISO n'a pas les programmes Wine.

## v0.59 (une horloge à aiguilles, du côté Wine)

**Un clic sur l'heure, en bas à droite, ouvre une horloge à aiguilles** (`lexos-horloge`, `bureau/horloge.c`, dessinée et codée par Alex avec Claude). La fenêtre monte de la barre, une lentille s'allume et projette sa lumière, l'horloge grandit dedans, et ses aiguilles tournent de midi jusqu'à l'heure qu'il est. Dessous : la date et le mois, avec le jour dans un rond orange.

![L'horloge du côté Wine, ouverte au-dessus de la barre](docs/v0.59-horloge.png)

- Elle se ferme si on reclique sur elle ou sur l'heure, si une autre fenêtre devient active, ou si on change de monde.
- Elle laisse libre le bord droit, où sortent les favoris.
- **Une seule horloge** : la barre ne montre plus la date, et l'ancien panneau du calendrier de `lexos-menu` est enlevé.
- Elle redessine une fois par minute fermée, une fois par seconde ouverte, jamais du côté Linux.

**Essais :** `make test-x` l'ouvre d'un clic et compare ses deux aiguilles et le jour entouré avec l'heure où la photo a été prise. Un 2e clic la ferme, et elle s'en va avec le côté Wine.

**Contre-épreuves :** quatre copies cassées exprès : les aiguilles figées à midi, le rond sur le mauvais jour, le clic qui ne ferme plus, l'horloge qui reste du côté Linux. Les quatre font tomber l'essai, au bon endroit.

**Limites honnêtes :**
- seulement le mois en cours : on ne peut plus feuilleter les autres mois ;
- si une fenêtre change derrière pendant qu'elle est ouverte, les deux coins du haut gardent l'ancienne image jusqu'à ce qu'on la ferme ;
- l'essai regarde l'horloge arrivée, pas chaque image de l'animation.

## v0.58 (deux mondes, chacun le sien)

**Un seul noyau, deux mondes qui ne se ressemblent pas.** Le côté Linux suit lexOS-2.0. Le côté Wine a son propre look, dessiné par Alex dans un studio, morceau par morceau. Chaque côté a un seul dock, une seule horloge et une seule recherche.

![Le côté Linux : la grande horloge, les tuiles, et le dock avec ses fenêtres](docs/v0.58-linux.png)

![Le côté Wine : le fond LexOS Pro, le menu au centre, les favoris en ronds](docs/v0.58-wine.png)

![Le terminal de LexOS, du côté Wine](docs/v0.58-terminal.png)

**Pour changer de monde : Ctrl+Alt+L, ou Ctrl+Alt+W** (si Windows garde le premier pour lui, dans `make voir`). Une petite fenêtre avec une barre qui se remplit dit où on va, puis s'en va (`lexos-passage`, moins d'une seconde). Elle ne fait que montrer : le monde a déjà changé quand elle arrive, et on peut revenir tout de suite.

**Le côté Linux :**
- **plus de barre en bas** : une fenêtre agrandie va jusqu'au bas de l'écran ;
- **un nouveau dock** (`lexos-dock-linux`, réglé par `/etc/lexos/dock-linux.conf`) : une colonne aux bouts ronds. Sous un trait orange, **une tuile par fenêtre ouverte** : contour orange pour celle qui a le clavier, pâle si elle est réduite. Le nom s'écrit à côté de la tuile sous la souris ;
- **le bouton d'arrêt, en haut à droite** : Éteindre et Redémarrer, toujours en deux clics ;
- **des pages** quand les tuiles du bureau n'entrent pas toutes : la roulette, ou les pastilles du bas.

**Le côté Wine :**
- **le bouton Démarrer au centre** : le L orange. Son menu (`lexos-menu`) a une recherche, les applications épinglées, « Toutes les applis », des raccourcis et le bouton d'arrêt. Un clic droit sur le L ouvre les outils. Tout vient de `/etc/lexos/menu.conf` ;
- **les favoris** (`lexos-favoris`), comme dans OnionNav : des ronds à moitié cachés au bord droit, qui sortent quand la souris approche. Un point vert : le programme est ouvert. « + » en ajoute un, un clic droit l'enlève (`/etc/lexos/dock-wine.conf`) ;
- **la date et l'heure**, avec un calendrier. Le Wi-Fi, le Bluetooth et le son sont pâles : LexCore n'a pas encore ces pilotes, et le panneau le dit ;
- **le fond LexOS Pro**, l'image officielle d'Alex (`bureau/fonds/lexos-pro.png`), changée en PPM à la construction. Sans elle, une courbe de lumière la remplace ;
- **le terminal** (`lexos-terminal`, puis `lexterm`) : une pluie à 45° écrit LEXCORE, l'invite est `nom-@-lexcore->`, et la ligne se colore pendant qu'on tape. Les couleurs sont dans `/etc/lexos/couleurs.conf`, que la commande `couleurs` montre et change.

**Essais :** `test-x`, `test-dock` et `test-ecran` suivent les deux mondes (les tuiles des fenêtres, l'arrêt, les pages, l'image du fond, le menu du centre, les favoris, la petite fenêtre du passage, Ctrl+Alt+W). `make test-wine` ouvre ses programmes par le menu et les favoris.

**Contre-épreuves :** neuf copies cassées exprès : le L qui n'ouvre plus le menu, les favoris qui ne sortent plus, l'image du fond enlevée, Ctrl+Alt+W débranché, les tuiles des fenêtres oubliées, le nom qui ne suit pas la roulette, les pages bloquées sur la première, la fenêtre du passage qui reste, puis qui garde le clavier. Les neuf font tomber l'essai, au bon endroit. La dernière a d'abord montré un trou dans l'essai (la fenêtre était déjà partie au retour) : il va et revient maintenant en une seconde. Sans KVM, le bureau met maintenant près de 30 secondes à se dessiner sur la machine d'essai (trois programmes de plus à lancer) : les essais attendent donc de le voir (`outils/bureau-pret.sh`) au lieu de compter 15 secondes.

**Limites honnêtes :**
- les fenêtres sans icône connue ont seulement leur première lettre, dans le dock Linux ;
- pas encore de gestionnaire de fichiers ni de réglages du côté Linux ;
- un programme Linux s'ouvre toujours du côté Linux, et un `.exe` du côté Wine ;
- `lexterm` n'a pas de Ctrl+Z ni de tâches en arrière-plan à reprendre ; un `export` dans une ligne composée (`export A=1; ls`) est oublié après la ligne ;
- seul le 1024 x 768 est essayé ;
- l'invite de commandes et les programmes de Wine sont en anglais ; le gestionnaire des tâches laisse une petite fenêtre vide en haut à gauche.

## v0.57 (le bureau Linux au look de lexOS-2.0)

**Le côté Linux prend le look « Professionnel » de [lexOS-2.0](https://github.com/alexmarceauprevost812-source/lexOS-2.0)**, le bureau d'Alex : fond presque noir, grande horloge blanche, tuiles orange. Là-bas, c'est une page web. Ici, il est **redessiné en C**, léger, pour marcher sur la clé USB et sur un vieux PC.

![Le bureau Linux de LexOS : la grande horloge, les tuiles orange et la barre « chercher »](docs/v0.57-bureau.png)

- **`lexos-ecran`** (nouveau, `bureau/ecran.c`) dessine l'horloge, la date et les tuiles. Un bout de script de LexOS s'écrit derrière, très pâle.
- **Les tuiles** viennent de **`/etc/lexos/bureau.conf`** (nom | icône | commande), comme le dock. La grille se refait toute seule quand le fichier change. Il y a huit tuiles : terminal, éditeur, calculatrice, horloge, bloc-notes, matériel, yeux et à propos.
- **La barre « chercher »** : un clic, un bout du nom, Entrée. Les flèches choisissent, Échap ferme. Elle cherche des deux côtés, Linux et Wine.
- **Le terminal montre les accents** : il lisait l'UTF-8 de travers (« Ã© » au lieu de « é »).
- Le côté Wine ne change pas. La barre du bas et le dock non plus, pour l'instant : c'est le prochain morceau.

**En règle :** le look et le script viennent de lexOS-2.0 (MIT, même auteur). Les polices Audiowide et JetBrains Mono sont sous licence OFL, avec leurs textes dans `polices/`. Les icônes sont dessinées par `outils/icones.py`.

**Essais :** `make test-x` a une troisième machine pour ce bureau (`outils/test-ecran.sh`) : l'horloge avance, le script s'écrit sans toucher aux tuiles, un clic lance l'application (titre vérifié), « chercher » avec Entrée, la flèche, Échap et un clic à côté, `bureau.conf` changé en marche, et l'aller-retour par le côté Wine.

**Contre-épreuves :** sept copies cassées exprès, et l'essai tombe à chaque fois : le script qui écrit sur les tuiles, l'horloge figée, `bureau.conf` jamais relu, Échap qui lance quand même, le bureau Linux qui reste du côté Wine, une tuile de couleur sans sa couleur (un vrai défaut, trouvé par cet essai) et « Éteindre » sans la question.

**Limites honnêtes :**
- pas encore de gestionnaire de fichiers ni de réglages du côté Linux : les tuiles « mes fichiers », « paramètres » et « corbeille » de lexOS-2.0 n'y sont donc pas ;
- l'éditeur (xedit) et la calculatrice (xcalc) sont de vieux programmes de X, en anglais et sans le look ;
- seul le 1024 x 768 est essayé ; une grille de plus de seize tuiles ne montre que les premières ;
- sur la clé USB (sans Wine), la tuile bloc-notes est pâle et ne lance rien.

## v0.56 (la souris marche dans la fenêtre, sans cliquer)

**Dans la fenêtre de `make voir`, la souris ne bougeait pas tant qu'on n'avait pas cliqué dedans** (trouvé par Alex). Une souris PS/2 envoie des petits pas, et QEMU ne les donne qu'à une fenêtre qui a « attrapé » la souris. LexCore sait maintenant lire la **position exacte** que la fenêtre connaît : le pointeur de LexOS va où est celui de Windows, sans clic.

- **`src/vmmouse.c`** (nouveau) parle à la machine virtuelle par le protocole vmmouse, que QEMU offre d'office. `/dev/input/event2` montre ces positions comme une tablette, et Xorg la lit à côté de la souris PS/2.
- **Un vrai PC n'y touche pas** : le port n'est essayé que si le processeur se dit virtuel (CPUID), et seulement quand Xorg ouvre `event2`. La souris PS/2 y reste comme avant.
- **Les petits pas marchent encore** dans la même machine. QEMU ajoute un faux pas à chaque geste ; il est enlevé, sinon le pointeur dériverait.

**Essais :** `make test-souris` (nouveau, dans `make test`) compare des photos de deux machines, au point près. Avec vmmouse : la position, les petits pas, puis un clic qui ouvre Démarrer. Sans vmmouse, comme un vrai PC : les petits pas et le clic.

**Contre-épreuves :** le faux pas laissé (le pointeur dérive d'un point), la position redite à chaque clic (le clic tombe ailleurs), vmmouse jamais allumée : les trois tombent.

**Limites :** VirtualBox n'offre pas vmmouse ; il faut y choisir « Souris PS/2 » et cliquer dans la fenêtre. L'essai en fenêtre a été fait avec une souris simulée.

## v0.55 (bouger la souris pendant le démarrage)

**Bouger la souris ou taper une touche au début du démarrage faisait planter LexCore** (« PANIQUE, faute de page »). Trouvé par Alex, du premier coup, avec `make voir`. À chaque geste, le noyau réveille les programmes qui l'attendent. Mais pendant les premières secondes, le multitâche n'est pas encore prêt, et il cherchait dans une liste qui n'existait pas. Un vrai PC aurait planté pareil.

- **Corrigé** : avant le multitâche, un geste n'a personne à réveiller, et le démarrage continue.
- **Pourquoi les essais ne l'avaient pas vu** : personne n'y touchait à rien avant « LexCore est prêt ».

**Essais :** `make test-impatient` (nouveau, dans `make test`) démarre deux machines pendant que quelqu'un d'impatient bouge et clique dans l'une, et tape des lettres, Entrée et Ctrl+C dans l'autre, sans arrêt. Le démarrage complet, celui de `make voir`, a aussi été essayé comme ça à la main : 126 essais sur 126.

**Contre-épreuve :** le noyau v0.54 tombe à la souris et au clavier, à la même adresse que sur la photo d'Alex.

## v0.54 (le matériel trouvé, et le guide de la clé USB)

**La clé USB est prête pour un premier essai sur un vieux PC.** Le guide, en mots simples : **[docs/essai-vraie-machine.md](docs/essai-vraie-machine.md)**.

![Le résumé du matériel à la fin du démarrage](docs/essai-materiel.png)

- **Le matériel trouvé** : à la fin du démarrage, un résumé court dit ce que LexCore voit : processeur, mémoire, écran, disques, clavier, souris. Il dit aussi ce qu'il voit **sans savoir s'en servir** : carte graphique, réseau, USB, disque NVMe.
- Sur la clé, il reste 6 secondes à l'écran avant le bureau, le temps d'une photo. Pour le revoir : `materiel`, dans le Terminal ou la console (`/proc/materiel`). Il part aussi sur le port série.
- **Le clavier est vraiment essayé** : LexCore lui demande un écho. Avant, il écrivait « Clavier OK » même sur un PC sans clavier.
- Les disques en plus sont comptés sans leur parler : aucune commande ne part vers eux.

**Essais :** `make test-materiel` (dans `make test`) démarre deux PC : un complet (deux disques SATA, un CD, un NVMe, réseau, USB) et un presque vide (ni disque ni PS/2). Chaque ligne du résumé est vérifiée, et les disques restent identiques (sha256). `make test` tape aussi `materiel`.

**Un essai corrigé :** sur GitHub, l'essai du serveur X de la v0.53 est tombé, parce que sa machine n'avait pas démarré. La cause probable : les ports des essais étaient dans la plage que Linux prête au hasard aux connexions, et QEMU meurt si le sien vient d'être emprunté (reproduit ici). Ils sont maintenant ailleurs. L'essai dit aussi pourquoi la machine n'a pas démarré, et GitHub garde tous les journaux.

**Contre-épreuve :** un clavier annoncé présent sur un PC sans PS/2, et le deuxième disque oublié : les deux tombent.

**Limites honnêtes :**
- essayé dans QEMU seulement, jamais encore sur un vrai PC ;
- un clavier USB ne marche que si le BIOS l'émule en PS/2, et certains BIOS ne répondent pas à l'écho : le résumé dit alors « essaie-le quand même » ;
- un seul disque est lu et nommé ; les autres sont seulement comptés ;
- LexCore n'utilise pas plus de 768 Mo de mémoire environ, même si le PC en a plus.

## v0.53 (l'heure juste, même sous KVM et sur les vieux PC)

**L'horloge avançait de 20 à 30 % trop vite sous KVM.** Au démarrage, le noyau mesurait la vitesse du processeur en comptant 50 interruptions du minuteur. Mais KVM redonne d'un coup celles qui se sont perdues pendant que le noyau s'installait : les 50 tics passaient trop vite. Le noyau croyait le processeur à environ 1900 MHz, au lieu de 2381.

- **La mesure lit maintenant un compteur, pas des interruptions** : le canal 2 du minuteur, cinq fois 50 ms, et la plus courte est gardée (un retard ne peut qu'allonger).
- **Le temps vient du meilleur compteur du PC** (`src/compteur.c`) :
  1. le **TSC**, le compteur du processeur, seulement s'il est **invariant** (CPUID le dit) : le même pas à toutes les vitesses ;
  2. sinon le **HPET**, une puce à part qui dit elle-même son pas ; le noyau vérifie qu'il compte vraiment ;
  3. sinon un tic par interruption, comme avant.
- Le démarrage dit lequel est pris. L'option `compteur=tsc`, `hpet` ou `pit` force le choix.
- L'heure fine (nanosecondes) est calculée exactement, au lieu d'être arrondie au pas d'une microseconde.

**Essais :** `make test-horloge` (dans `make test`) démarre six machines : le HPET, le TSC demandé et aucun compteur en émulation ; le HPET, le TSC demandé et le TSC invariant sous KVM. Chacune compte 2 secondes contre l'horloge CMOS : 200 ou 201 tics partout.

**Contre-épreuve :** l'ancien étalonnage remis (243 à 246 tics, et 241 à 264 avec le noyau v0.52), le pas du HPET faussé de 10 % (222 et 223), un TSC pas invariant pris quand même : les trois tombent. Ma première copie de l'ancien étalonnage passait : elle comptait après les nouvelles mesures, donc une fois les interruptions en retard rattrapées.

**Limites honnêtes :**
- sans `/dev/kvm`, les trois machines KVM sont sautées, et l'essai le dit ;
- sans TSC invariant ni HPET, un tic perdu l'est pour de bon ;
- certains PC récents peuvent arrêter le vieux minuteur (PIT). LexCore s'en sert encore pour ses 100 interruptions par seconde : sur un tel PC, il ne démarrerait pas ;
- rien n'est encore essayé sur un vrai PC.

## v0.52 (le bureau noir et orange, le dock, le logo animé)

**Le bureau de LexOS prend le look de lexos-gamer** : métal noir brossé, courbe de lumière orange, barre des tâches aux coins en biais et dock à droite. Tout reste en C, léger, et sans aucune image de départ (l'image LexOS Pro est arrivée à la v0.58, du côté Wine).

![Le bureau de LexOS : le fond noir et orange, le logo, la barre et le dock](docs/v0.52-bureau.png)

![Le côté Wine : le Bloc-notes, lancé d'un clic dans le dock](docs/v0.52-bloc-notes.png)

- **La barre des tâches** : « Démarrer » avec le L orange, puis au centre les icônes épinglées (le L, Rechercher, Fichiers) et un bouton par fenêtre. À droite, le côté Linux ou Wine et l'heure. Tout ce que la barre faisait avant marche encore.
- **Rechercher** ouvre un menu où l'on tape un bout du nom, avec ou sans accents ; Entrée lance le programme. Il cherche des deux côtés, Linux et Wine.
- **Le dock** : une icône et un nom par application. Celle sous la souris s'éclaire en orange. Ses applications viennent de **`/etc/lexos/dock.conf`** (nom | icône | commande), autant qu'on veut, et il se refait tout seul quand le fichier change.
- **La roulette fait défiler le dock** quand tout n'entre pas : une application par cran, en douceur, sans faire le tour. Une flèche orange dit de quel côté il en reste.
- **La barre et le dock réservent leur place** (`_NET_WM_STRUT`) : une fenêtre agrandie s'arrête avant eux.
- **Le logo LexOS en néon** s'allume et respire au centre de l'écran pendant que le bureau démarre dessous (clé USB et `make voir`). Une touche ou un clic le passe.
- **`lexos-titres`** (nouveau) donne la liste des fenêtres ouvertes, avec leur place : les essais s'en servent pour vérifier les titres.

**En règle :** aucun logo de marque. Les icônes sont dessinées pour LexOS par `outils/icones.py`, et le fond est calculé par `lexos-fond`. Les images de lexos-gamer ne sont pas reprises : son registre des composants ne dit pas d'où elles viennent. Le logo néon reprend le dessin de LexOS-pro (MIT, même auteur).

**Essais :**
- **`make test-x`** a une deuxième machine pour le dock (`outils/test-dock.sh`) : clic sur chaque application (titre vérifié), fenêtre agrandie, dock.conf de 40 applications, roulette sur le dock et à côté, bouts de liste ;
- **`make test-wine`** lance le Bloc-notes par le dock, donc par le Portail ;
- **`make test-iso`** doit voir le logo changer de luminosité avant le bureau.

**Contre-épreuve :** cinq bureaux cassés exprès, chacun dans sa machine : le dock débranché, une mauvaise commande dans dock.conf, la place réservée oubliée, la roulette inversée, la limite de fin oubliée. Les cinq font tomber l'essai, au bon endroit. Une clé USB au logo figé tombe aussi (une seule luminosité vue, contre 5 à 7).

**Trois essais corrigés en chemin** (le bureau était bon, c'est l'essai qui se trompait) :
- l'endurance graphique jugeait la mémoire sur deux instants. Un petit programme de plus ou de moins à ce moment-là (2492 Ko, mesurés, et rendus au complet) ressemblait à une fuite. Elle compare maintenant le plus bas de chaque moitié ; trois séries avec une vraie baisse tombent encore ;
- winefile s'ouvre en 708 x 547 au lieu de 768 x 577 : Wine prend les trois quarts de la place libre, et le dock réserve la sienne ;
- le logo de la clé était photographié trop rarement ; l'essai prend dix photos de suite.

**Limites honnêtes :**
- « Fichiers » est le gestionnaire de Wine : il s'ouvre du côté Wine. Sans Wine (sur la clé USB), Fichiers et le Bloc-notes sont pâles et ne lancent rien ;
- le dock montre le fond d'écran au travers, mais pas une fenêtre qu'on glisserait dessous ;
- le fond suit la taille de l'écran, mais seul le 1024 x 768 est essayé ;
- dock.conf est relu toutes les deux secondes : un changement n'est pas instantané.

## v0.51 (la clé USB : BIOS et UEFI)

**`make iso-cle` fabrique l'ISO de la clé USB : LexOS démarre en mémoire et affiche son bureau tout seul, sur un PC BIOS ou UEFI, sans rien installer.** Le fichier est `build/lexos-cle.iso` (172 Mo). **Ce n'est pas encore le moment de l'essayer sur un vrai PC** : l'horloge et le guide viennent d'abord.

- **Une seule ISO pour les deux** : elle contient le GRUB des PC BIOS et celui des PC UEFI. Le menu attend 10 secondes. Le premier choix, « LexOS, essayer sans installer », est le mode `vraie-machine` de la v0.50 : les disques du PC restent verrouillés.
- **« LexOS, mode texte »** est le choix de secours, en BIOS seulement : ce mode d'écran n'existe pas en UEFI.
- **Le bureau part seul** (option `bureau` du noyau, `lexos-demarrer`) : plus besoin de taper de commande.

**Trois défauts trouvés en chemin, qui auraient touché de vrais PC :**
- sans contrôleur PS/2 (bien des PC récents), LexCore restait gelé au démarrage : il attendait la fin d'un tampon qui répond toujours « encore un octet » ;
- en UEFI, le disque du PC n'était pas vu : le micrologiciel éteint les ports SATA en partant. Le pilote AHCI les réveille maintenant lui-même ;
- les premières lignes du démarrage étaient perdues, avec des cases blanches à leur place.

**Un quatrième, trouvé par l'endurance graphique** : la mémoire libre baissait parfois d'un coup de 2068 Ko, la taille exacte de BusyBox. Pour lancer un programme, le noyau le copiait d'abord en entier dans son tas. Quand plusieurs programmes partaient en même temps, le tas grossissait, et il ne rapetisse jamais. Les programmes Linux se chargent maintenant par morceaux de 64 Ko, et un essai du démarrage surveille le tas. (Un `.exe` passe encore en entier : le Portail en a besoin.)

**Essais :** **`make test-iso`** (nouveau, dans `make test`) branche la même ISO comme une clé USB sur trois PC de QEMU : BIOS, UEFI, et UEFI sans PS/2 ni port série. La console puis le bureau doivent être à l'écran, sans que personne ne tape rien, et le disque de chaque PC doit rester identique (sha256).

**Contre-épreuve :** les trois corrections cassées exprès. Le premier passage n'en a attrapé qu'une : l'essai reprenait des photos jusqu'à en trouver une bonne. Il est plus sévère maintenant, et les trois tombent. Avec l'ancien chargeur de programmes, l'essai du tas tombe aussi (2206 Ko de plus).

**Limites honnêtes :**
- essayé dans QEMU seulement, avec SeaBIOS et OVMF ;
- **un clavier et une souris USB ne marcheront que si le BIOS les fait passer pour du PS/2** (« USB legacy support »). Sur un PC sans PS/2, le bureau s'affiche, mais on ne peut rien y faire. Un pilote USB viendra plus tard ;
- en UEFI, LexCore ne trouve pas l'ACPI : « Éteindre » arrête les programmes, mais ne coupe pas le courant ;
- Secure Boot doit être désactivé ;
- le côté Wine est vide : Wine n'est pas sur la clé ;
- le pilote sait aussi remettre à zéro un lien SATA coupé, mais QEMU n'en a pas besoin : cette partie n'est pas prouvée.

## v0.50 (la sécurité des vrais PC, et le disque en mémoire)

**LexCore ne peut plus écrire sur un disque qui n'est pas à lui.** C'est la première marche vers la clé USB : avant d'essayer LexOS sur un vrai PC, il faut être sûr que Windows et les fichiers de ce PC ne risquent rien.

- **Le verrou est dans les pilotes**, pas seulement dans ext2. Au démarrage, le disque du PC est verrouillé. En AHCI, seules deux commandes partent alors : « qui es-tu ? » et « lire ». En PIO, l'écriture est refusée avant la première commande.
- **Une étiquette ouvre le verrou** : les disques fabriqués par `outils/disque.sh` s'appellent `LEXCORE` dans leur superbloc ext2. Tout autre disque (Windows, Linux, table de partitions) reste en lecture seule.
- **Le mode `vraie-machine`** (une option du noyau) garde le verrou fermé pour de bon, même devant un disque étiqueté. Il ne monte aucun disque du PC et saute les essais qui écrivent.
- **Le disque en mémoire** : GRUB charge une image ext2 en RAM (module Multiboot), et LexCore en fait sa racine. Tout ce qu'on écrit y va, et disparaît à l'arrêt. L'image fait 142 Mo : la racine sans Wine et sans les bibliothèques de 3D (Mesa et LLVM, 221 Mo à elles seules).

**Essais :** **`make test-verrou`** (nouveau, dans `make test`) démarre trois machines : AHCI, PIO, et un disque sans étiquette. Le noyau y essaie pour de vrai d'écrire, puis le sha256 du disque entier est comparé, avant et après.

**Contre-épreuve :** chacune des trois gardes (AHCI, PIO, étiquette) enlevée exprès, dans trois copies du dépôt. Chaque fois, le disque du PC a changé et l'essai est tombé.

**Limites honnêtes :**
- essayé dans QEMU seulement, jamais sur un vrai PC ;
- le bureau n'est pas essayé à partir de l'image en mémoire dans cette version (il l'est depuis la v0.51) ;
- un disque qui porterait l'étiquette `LEXCORE` par hasard serait ouvert en écriture hors du mode `vraie-machine` ;
- si GRUB plaçait l'image au-delà de 768 Mo, une autre façon de la lire prendrait le relais. Elle est écrite, mais GRUB ne l'a jamais fait dans les essais (384 Mo, 1 Go et 3 Go de RAM) ;
- NVMe : LexCore n'a pas de pilote pour ces disques, donc il ne les voit pas.

## v0.49 (le côté Linux et le côté Wine)

**LexOS a maintenant deux côtés, et Ctrl+Alt+L passe de l'un à l'autre.** Les programmes Linux sont d'un côté, sur le fond bleu ; les programmes Windows, que Wine fait rouler, sont de l'autre, sur un fond lie de vin.

![Le côté Wine de LexOS : le Démineur de Wine ouvert, et le menu des programmes Windows](docs/v0.49-cote-wine.png)

- **Chaque côté a ses fenêtres, son fond et son menu.** La barre des tâches ne montre que les fenêtres du côté où l'on est. Un bouton (« Linux » ou « Wine »), près de l'heure, fait la même chose que Ctrl+Alt+L.
- **Le tri est automatique** : Wine donne à ses fenêtres le nom du programme (`notepad.exe`), et `lexos-fenetres` range de son côté tout ce qui finit par `.exe`. Un programme qui s'ouvre amène de son côté.
- **Le clavier suit** : chaque côté le rend à sa dernière fenêtre. Les programmes cachés ne sont pas réduits : ils continuent de travailler, et Wine n'a rien à refaire au retour.
- **Quatre programmes de Wine de plus dans le menu** : le Démineur, WordPad, Fichiers et les réglages de Wine, en plus du Bloc-notes. Ils viennent tous de Wine, aucun de Microsoft.
- **`make voir`** (nouveau, `outils/voir.sh`) ouvre LexOS dans une fenêtre, avec la souris et le clavier, pour essayer soi-même chaque morceau. Le disque est jeté à la fin : on peut tout casser. Avec KVM, le bureau est là en une minute environ, ou cinq quand il faut tout reconstruire.
- Tout passe par la norme EWMH (`_NET_CURRENT_DESKTOP`, `_NET_WM_DESKTOP`) : la barre et le gestionnaire de fenêtres se parlent comme sur un bureau Linux ordinaire.

**Essais :**
- **`make test-x`** ouvre un xterm déguisé en `essai.exe`, change de côté au clavier puis avec le bouton, et tape de chaque côté : trois fichiers prouvent que le clavier a suivi.
- **`make test-wine`** fait l'aller-retour avec le vrai Bloc-notes, y tape encore, puis ouvre les quatre autres programmes par le menu, avec une photo de chacun.
- **`make test-endurance-x`** change de côté deux fois par tour, sous la charge.

**Contre-épreuve :** quatre choses cassées exprès, dans deux copies du dépôt. Chacune fait tomber son essai :
- le clavier pas rendu après le changement de côté : ce qu'on tape n'arrive plus, ni dans le xterm, ni dans le Bloc-notes (510 → 510 pixels) ;
- le fond pas changé, et le bouton de la barre débranché : les photos le voient ;
- les `.exe` pas reconnus : la fenêtre s'ouvre du côté Linux.

**Limites honnêtes :**
- « le programme s'ouvre et se dessine » est essayé ; se servir à fond de WordPad ou de Fichiers ne l'est pas ;
- Wine ouvre ses fenêtres l'une par-dessus l'autre, en haut à gauche ;
- les programmes de Wine sont en anglais ;
- pas de 3D : ni jeux récents, ni pilote de carte graphique (étape 5) ;
- **sous KVM, l'essai de l'horloge échoue au démarrage** (vu dans `make voir`) : le compteur du processeur y est mal étalonné. Un vrai PC pourrait avoir le même défaut ; c'est à corriger avant l'essai sur clé USB. Les essais habituels roulent sans KVM ;
- **ne pas démarrer cette version sur un vrai PC** : ses essais du démarrage écrivent sur le premier disque trouvé. Le verrou est arrivé à la v0.50 ;
- Ctrl+Alt+L est aussi un raccourci de LexOS-pro (retour à Windows) : si LexCore roule un jour dedans, un des deux devra changer.

## v0.48 (l'habillage du bureau est fini)

**On peut maintenant éteindre l'ordinateur, tirer les bords des fenêtres, et écrire dans un terminal aux lettres lisses.** Ce sont les trois manques notés à la v0.47.

![Le bureau de LexOS : un xterm en DejaVu lisse, le menu ouvert, et « Éteindre ? Reclique »](docs/v0.48-bureau.png)

- **Éteindre et redémarrer** :
  - le menu LexOS a deux lignes de plus. Le premier clic pose la question (« Éteindre ? Reclique »), le deuxième part : un clic de travers ne ferme rien ;
  - **`/bin/arret`** (`linux/arret.c`) fait comme l'arrêt d'un Linux : il demande à tous les programmes de finir (`SIGTERM`), attend jusqu'à 8 secondes, tue ceux qui restent, vide le disque, puis appelle `reboot` ;
  - **l'appel `reboot`** existe dans le noyau, avec les nombres magiques de Linux, pour root seulement. Le noyau attend que plus personne ne soit au milieu d'une écriture ;
  - **`src/arret.c`** coupe le courant par l'ACPI, écrit d'après la norme publique : il lit les tables du BIOS (RSDP, RSDT, FADT, DSDT) et y trouve le port et la valeur de l'état « éteint » (S5). Rien n'est réglé d'avance pour QEMU ;
  - dans le shell de LexCore : `eteindre` et `redemarrer`.
- **Tirer les bords** : un bord ou un coin change la taille de la fenêtre, et le pointeur change de forme au-dessus. Le bord d'en face ne bouge pas. Un terminal grandit par lettres entières, et la fenêtre ne passe ni sous la barre ni au-dessus de l'écran.
- **xterm en DejaVu Sans Mono**, lissé (`xorg/XTerm`).
- **Réduire, essayé avec le Bloc-notes de Wine**, et cela a montré un vrai bogue : il revenait à l'écran, mais sans le clavier. Wine se croit encore réduit un court instant et refuse le clavier qu'on lui offre ; et quand il le prend, sa zone de texte ne le reçoit pas. `lexos-fenetres` le lui offre donc jusqu'à ce qu'il le prenne, puis le lui retire et le lui redonne une fois, comme un clic ailleurs suivi d'un retour.

- **Un disque qui ne répond pas en 30 secondes n'abîme plus rien.** C'est un vieux défaut, trouvé pendant les essais, quand sept machines virtuelles écrivaient en même temps sur le PC. LexCore abandonnait la commande, mais la carte y travaillait encore ; la lecture suivante « réussissait » avec des zéros, et ext2 les réécrivait à la place du superbloc, ou le noyau paniquait. Maintenant :
  - le lien avec le disque est remis à zéro, comme le fait Linux, et la commande est refaite une fois ;
  - le pilote vérifie que la carte a vraiment transféré tous les octets ;
  - ext2 ne croit ni ne réécrit un superbloc invalide.

**Essais :**
- **`make test-lent`** (nouveau, dans `make test`) freine le disque de QEMU au-delà de 30 secondes. Frein levé : la commande refaite réussit et la copie est juste, octet par octet. Frein gardé : lecture seule, sans panique, superbloc intact.
- **`make test-arret`** (nouveau, dans `make test`) : `arret redemarrer` pendant qu'un programme écrit sur le disque et refuse `SIGTERM`, puis `e2fsck` trouve le disque sain ; `eteindre` coupe le courant, et QEMU s'arrête tout seul.
- **`make test-x`** tire le coin puis le bord gauche d'un xterm : sa place est juste au pixel près, et `stty size` y répond « 16 52 ». Il vérifie que les lettres sont lisses, et finit par Éteindre, dans le menu.
- **`make test-wine`** réduit le Bloc-notes, le ramène, y tape encore, puis tire son coin : Wine redessine dedans.
- `/bin/utilisateurs` : l'utilisateur `wine` ne peut pas éteindre la machine (`EPERM`).

**Contre-épreuve :** huit choses cassées exprès, dans des copies du dépôt. Chacune fait tomber son essai :
- les bords débranchés : le xterm et le Bloc-notes gardent leur taille ;
- la question enlevée : la machine s'éteint au premier clic ;
- xterm remis en police bitmap : 0 point gris au bord des lettres, au lieu de 1281 ;
- le clavier offert une seule fois : ce qu'on tape n'arrive plus dans le Bloc-notes revenu ;
- la coupure du courant, puis le redémarrage, enlevés : QEMU ne s'arrête plus ;
- la garde « root seulement » enlevée : l'utilisateur `wine` éteint vraiment la machine au milieu des essais ;
- l'ancien pilote du disque : la commande n'est jamais refaite.

**Erreur trouvée en chemin :** l'endurance de la nuit du 23 décembre était rouge, dans la partie « Linux » seulement. LexCore n'y était pour rien : cette partie n'installait pas les en-têtes de X11, dont le bureau a besoin depuis la v0.46. C'est corrigé.

**Limites honnêtes :**
- **Wine n'attend son explorateur que 10 secondes** (c'est fixé dans son code). Sous QEMU sans accélération, si la machine est déjà très chargée, un programme Windows graphique peut donc refuser de s'ouvrir (« The explorer process failed to start »). La v0.47 fait pareil avec la même charge. `make test-endurance-x` ouvre maintenant le Bloc-notes avant de mettre la charge ;
- `test-lent` prouve que la commande est refaite, mais il ne reproduit pas le superbloc abîmé : je l'ai vu une fois, sous la vraie surcharge du PC, et la cause (des zéros crus puis réécrits) est déduite du code. La vérification du superbloc n'a donc pas sa propre contre-épreuve ;
- éteindre n'a été essayé que sous QEMU. Sur un vrai PC, certains BIOS demandent en plus d'exécuter leur code AML (`_PTS`), ce que LexCore ne fait pas. Si le courant ne se coupe pas, il écrit « Tu peux couper le courant » : le disque est déjà à jour ;
- un programme qui a un texte non enregistré ne pose pas de question avant de se fermer ;
- pas de clavier dans le menu, et pas d'Alt+Tab ;
- les programmes de Wine gardent leur propre police, pas DejaVu.

## v0.47 (la barre des tâches de LexOS)

**Le bureau de LexOS est complet pour le quotidien :** une barre des tâches en bas de l'écran, un menu pour lancer les applications, et un bouton Réduire sur chaque fenêtre. Une seule commande lance tout : `lexos-bureau`.

![Le bureau de LexOS : le menu ouvert au-dessus de la barre des tâches, avec un bouton par fenêtre et l'heure](docs/v0.47-barre.png)

- **`lexos-barre`** (`bureau/barre.c`) :
  - le bouton **LexOS** ouvre le menu : Terminal, Bloc-notes, Horloge, Yeux. Une application absente du disque n'y est pas ;
  - **un bouton par fenêtre**. Un clic l'amène devant et lui donne le clavier ; un clic sur celle qui l'a déjà la réduit ; une fenêtre réduite revient par son bouton ;
  - **l'heure**, à droite. C'est l'heure de l'Est avec l'heure avancée, la même règle que l'horloge du noyau ;
  - la barre ne touche à aucune fenêtre elle-même : elle demande tout au gestionnaire, selon la norme EWMH (`_NET_CLIENT_LIST`, `_NET_ACTIVE_WINDOW`).
- **`lexos-fenetres`** apprend :
  - le bouton **Réduire**, qui n'existe que si la barre est là : sans elle, la fenêtre ne pourrait plus revenir. Si la barre s'arrête, les fenêtres réduites reviennent toutes seules ;
  - à garder la place de la barre : une fenêtre agrandie s'arrête juste au-dessus ;
  - à rendre le clavier à la **dernière fenêtre utilisée** quand on en ferme ou réduit une.
- **`lexos-bureau`** (un script) lance le fond, la barre et le gestionnaire.
- **Le noyau sait lancer les scripts `#!`.** C'est ce script qui a montré le trou : LexCore répondait « not found ». Comme sous Linux, c'est maintenant le noyau qui lit la ligne `#!interpréteur argument` et lance l'interpréteur avec le chemin du script et ses arguments. Il faut le bit `x`. Un script peut en lire un autre (4 niveaux au plus, puis `ELOOP`).

**Essais :**
- **`make test-x`** vérifie en plus, sur les photos et par les fichiers créés au clavier :
  - la barre : le bouton LexOS, un bouton par fenêtre, un seul allumé ;
  - Réduire A : elle est cachée, son bouton reste. Un clic sur ce bouton : elle revient à sa place, et `touch gamma` arrive chez elle ;
  - Agrandir A : elle s'arrête à la ligne près au-dessus de la barre ;
  - le bouton LexOS ouvre le menu ; Terminal ouvre un xterm, qui a le clavier (`touch delta`) et son bouton dans la barre ;
  - l'heure est écrite, et elle avance.
- **`famille`** essaie 7 cas de scripts `#!` : arguments, argument de la ligne en un seul morceau, pas de fin de ligne, pas de bit `x`, interpréteur absent, ligne vide, script qui se lit lui-même. Les mêmes 7 cas donnent les mêmes réponses sur un vrai Linux.
- `test-x` prend maintenant 8 minutes au lieu de 20 : les touches et la souris passent par une seule connexion à QEMU, qui s'arrête dès la fin.

**Contre-épreuve :** cinq choses cassées exprès (la place de la barre, Réduire, le clic dans la barre, le lancement depuis le menu, l'heure figée). Chacune fait tomber sa vérification, et `quebec`/`gamma`/`delta` n'arrivent plus où il faut.

**Erreurs trouvées en chemin :**
- ma vérification de Réduire regardait une zone où se trouvait le pointeur de la souris ;
- **l'échec rare de `course` dans la CI** (l'essai de la v0.42, puis l'endurance de la nuit du 22 décembre, au tour 754) venait de l'essai, pas du noyau. Il supposait qu'un thread dormait déjà dans `read` après 50 ms. Sur une machine figée un instant, le `close` passe avant, et `read` répond `EBADF`. L'ancien essai échoue aussi sur un vrai Linux si on retarde ce thread de 100 ms. L'essai recommence maintenant dans ce seul cas, et écrit ce qu'il a reçu.

**Limites honnêtes :**
- on ne redimensionne pas encore une fenêtre en tirant son bord ;
- le menu est écrit dans le programme, et il n'a ni « Éteindre » ni « Redémarrer » ;
- pas de clavier dans le menu, et pas d'Alt+Tab ;
- sous LexCore, `$0` d'un script est toujours son chemin complet ; Linux garde le chemin tel que tapé.

## v0.46 (le bureau de LexOS : le fond d'écran et le gestionnaire de fenêtres)

**LexOS a maintenant son propre bureau.** Le fond d'écran et le gestionnaire de fenêtres sont écrits pour LexOS, en C (GPL), avec libX11 et Xft. C'est le premier morceau de l'habillage LexOS-pro, choisi par Alex : notre gestionnaire de fenêtres, notre barre des tâches, une image LexOS, les polices DejaVu lisses.

![Le bureau de LexOS : le dégradé bleu, le Bloc-notes, ico, xclock, xeyes et deux xterm, chacun avec sa barre de titre et ses boutons](docs/v0.46-bureau.png)

- **`lexos-fond`** (`bureau/fond.c`) dessine un dégradé du bleu nuit au bleu LexOS, avec « LexOS » au centre en DejaVu Sans lisse. L'image devient le fond de l'écran. Le programme s'arrête ensuite : X garde l'image (`RetainPermanent`), et la note dans `_XROOTPMAP_ID`, où les programmes la cherchent.
- **`lexos-fenetres`** (`bureau/fenetres.c`, environ 450 lignes), le gestionnaire de fenêtres :
  - chaque fenêtre reçoit un cadre : une barre de titre bleue (grise pour les fenêtres qui n'ont pas le clavier), le titre en DejaVu lisse, et deux boutons, **Agrandir** et **Fermer** ;
  - **un clic n'importe où dans une fenêtre** la fait passer devant et lui donne le clavier. Le clic arrive quand même à l'application : le cadre l'attrape en mode synchrone, puis le rejoue (`XAllowEvents(ReplayPointer)`). Un clic dans le menu du Bloc-notes marche donc du premier coup ;
  - on tire une fenêtre par sa barre de titre ;
  - **Fermer** demande poliment à l'application de se fermer (`WM_DELETE_WINDOW`), et coupe la connexion de celles qui ne le savent pas ;
  - **Agrandir** fait couvrir tout l'écran à la fenêtre ; un deuxième clic la remet à sa place ;
  - ce que l'ICCCM demande à un gestionnaire : `WM_STATE`, `WM_TAKE_FOCUS`, le titre en UTF-8 (`_NET_WM_NAME`), et un `ConfigureNotify` envoyé au programme quand son cadre bouge. Wine en a besoin pour savoir où sont ses fenêtres à l'écran ;
  - les fenêtres sont posées là où elles le demandent. Celles qui ne demandent rien sont posées en cascade.
- Les deux programmes sont construits avec la glibc et les bibliothèques de Debian déjà sur le disque (libXft, fontconfig, FreeType, et DejaVu, qui étaient déjà là avec Xorg). Il faut seulement les en-têtes 32 bits pour les construire : `libxft-dev:i386`, ajouté à la CI.
- **twm reste sur le disque, en secours.** Les essais tournent maintenant sous le bureau de LexOS. Le gros essai d'endurance n'a plus besoin de lancer ico avant le gestionnaire : `lexos-fenetres` respecte la position de toutes les fenêtres.

**Essais :**
- **`make test-x`** (dans `make test`) démarre Xorg, `lexos-fond`, `lexos-fenetres` et deux xterm, l'un dans `/tmp/a`, l'autre dans `/tmp/b`. Ensuite :
  - photo : le dégradé exact de `fond.c`, « LexOS » au milieu, et les deux fenêtres avec leur barre de titre, dont **une seule** est bleue ;
  - la souris tire la barre de titre de A de 60 × 40 pixels : A a suivi et est devenue bleue, et le fond est revenu là où elle était ;
  - **clic dans B**, pointeur posé sur **A**, le clavier tape `touch quebec` : le texte est dessiné dans B, et c'est le shell de **B** qui crée `/tmp/b/quebec` ;
  - **clic dans A**, pointeur posé sur **B**, `touch beta` : c'est le shell de **A** qui crée `/tmp/a/beta` ;
  - clic sur **Fermer** de B : B est partie, le fond est revenu ;
  - clic sur **Agrandir** de A : A couvre l'écran, sa barre de titre en haut ;
  - `lexos-fond` répond 0, et `lexos-fenetres` n'a rien écrit dans son journal d'erreurs.
- **`make test-wine`** : le Bloc-notes s'ouvre sous `lexos-fenetres`, avec sa barre de titre, et le texte tapé y est dessiné.
- **`make test-endurance-x`** tourne sous le bureau de LexOS.

**Contre-épreuve :** sans le clavier donné au clic dans une fenêtre, et avec les boutons Fermer et Agrandir débranchés, `make test-x` tombe sur quatre points :
- `ls` répond `/tmp/a: beta quebec`, `/tmp/b:` (rien) ;
- le texte n'est pas dessiné dans B ;
- B ne se ferme pas ;
- A ne s'agrandit pas.

**Erreurs trouvées en chemin :** le gestionnaire a marché du premier coup. Les deux erreurs étaient dans ma vérification :
- la zone blanche de xterm A était cherchée trop bas : notre cadre met la barre de titre **au-dessus** de la position demandée, twm la mettait dedans ;
- elle exigeait que B ait le clavier au départ. Les deux xterm démarrent en même temps, et on ne sait pas lequel s'ouvre le dernier : la vérification demande maintenant qu'**une seule** des deux ait le clavier.

**Limites honnêtes :**
- **pas encore de barre des tâches** : c'est la prochaine pièce (bouton LexOS, un bouton par fenêtre, l'heure). Sans elle, il n'y a pas encore de bouton Réduire : une fenêtre réduite n'aurait aucun moyen de revenir ;
- on ne redimensionne pas encore une fenêtre en tirant son bord. Agrandir couvre tout l'écran ;
- xterm écrit encore en police bitmap : DejaVu lisse n'est que dans nos programmes. Le Bloc-notes a les polices de Wine ;
- les autres fenêtres d'une application (`WM_TRANSIENT_FOR`, les boîtes de dialogue) ont un cadre comme les autres, sans traitement à part.

## v0.45 (le gestionnaire de fenêtres : twm)

**Les fenêtres de LexOS ont maintenant une barre de titre.** C'est twm, le gestionnaire de fenêtres classique de X, tel que Debian le livre. On tire une fenêtre par sa barre de titre pour la déplacer. Un clic sur la barre de titre la fait passer devant et lui donne le clavier, qu'elle garde même quand la souris s'en va.

![twm sur LexCore : le Bloc-notes, ico, xclock, xeyes et deux xterm, chacun avec sa barre de titre](docs/v0.45-twm.png)

- **twm de Debian** (`twm` 1.0.10, 123 Ko), vérifié comme Xorg (SHA-256). La liste passe à 109 paquets. Le paquet `menu` de Debian, qui fabrique des menus automatiques, est ignoré : LexOS a sa propre configuration.
- **La configuration de LexOS** (`xorg/twmrc`, copiée dans `/etc/X11/twm/system.twmrc`) :
  - des barres de titre bleues. Celle de la fenêtre qui a le clavier est marquée d'un tramé ;
  - **clic sur la barre de titre** : la fenêtre passe devant, prend le clavier et le garde, puis suit la souris si on tire. `f.focus` de twm bascule (un deuxième clic rendrait le clavier à la souris) : ma fonction fait donc `f.unfocus` d'abord, pour qu'un clic donne toujours le clavier ;
  - clic droit sur la barre de titre : la fenêtre passe derrière ;
  - **clic sur le fond d'écran** : un petit menu LexOS (Terminal, Horloge, Rafraîchir) ;
  - `RandomPlacement` : une fenêtre sans position est placée seule. Sans ça, twm attend qu'on la place à la souris, et le Bloc-notes ne s'ouvrirait jamais tout seul.
- **La souris sans accélération** (`xorg.conf`) : le pointeur suit la souris pas à pas. Dans QEMU, la souris suit la main, et les essais visent une barre de titre au pixel près.
- **Les autres essais graphiques tournent sous twm** : le Bloc-notes de `test-wine` (qui doit avoir sa barre de titre, « Untitled - Notepad ») et les gros essais d'endurance.

**Essais :**
- **`make test-x`** (dans `make test`) démarre Xorg, twm et deux xterm, l'un dans `/tmp/a`, l'autre dans `/tmp/b`. Ensuite :
  - photo : le fond tramé, les deux fenêtres avec leur barre de titre, et le pointeur au centre ;
  - la souris de QEMU va sur la barre de titre de A et la tire de 60 × 40 pixels : sur la photo, A a suivi, et le fond est revenu là où elle était ;
  - le pointeur posé sur **B**, le clavier tape `touch quebec` : le texte est dessiné dans A, et c'est le shell de **A** qui crée `/tmp/a/quebec` ;
  - clic sur le titre de B, pointeur posé sur **A**, `touch beta` : c'est le shell de **B** qui crée `/tmp/b/beta` ;
  - le journal de Xorg ne doit avoir aucune erreur de fbdev ou d'evdev.
- **`make test-wine`** : le Bloc-notes s'ouvre sous twm, avec sa barre de titre.

**Contre-épreuves :**
- sans `f.focus` dans la configuration, twm donne le clavier à la fenêtre sous le pointeur : `quebec` tombe dans B et `beta` dans A, le texte n'est pas dessiné dans A, et `make test-x` tombe sur ces deux points ;
- quand la fenêtre ne bouge pas (la photo d'avant à la place de celle d'après), la vérification du déplacement tombe.

**Erreurs trouvées en chemin :**
- mon premier essai envoyait le pointeur au coin d'un seul grand saut (`mouse_move -2000 -2000`). QEMU découpe ce saut en paquets PS/2 dans une petite file, et il ne vide le reste qu'au mouvement suivant. Le déplacement suivant s'est donc perdu dans ce reste. Le pointeur est resté au coin, et mon clic est tombé sur le fond d'écran : le menu LexOS s'est ouvert, puis le relâchement sur « Terminal » a lancé un troisième xterm. L'essai bouge maintenant la souris par pas de 100 au plus ;
- mon script tapait `sendkey touch` (un mot entier) au lieu d'une touche par lettre : seules les Entrée arrivaient. Le focus était pourtant déjà juste : chaque Entrée est allée à la bonne fenêtre.
- sous twm, le gros essai d'endurance est tombé à chaque tour : « ico tourne » ne voyait plus rien changer. ico ne dit à twm que la **taille** demandée par `-geometry`, pas sa **position** : twm le plaçait au hasard (`RandomPlacement`), en haut à gauche, derrière le Bloc-notes. xclock, xeyes et xterm, eux, la disent. L'essai lance maintenant ico avant twm : twm prend les fenêtres déjà affichées là où elles sont.

**Limites honnêtes :**
- **le focus au clic ne marche que sur la barre de titre.** twm 1.0.10 ne sait pas donner le clavier sur un clic dans le contenu sans voler ce clic à l'application (on ne pourrait plus cliquer dans les menus du Bloc-notes). Un clic dans le contenu va à l'application, sans changer le focus. C'est le choix d'Alex ;
- c'est le look de twm (1988) : pas de thème, pas de barre des tâches, et les boutons de la barre de titre (réduire, redimensionner) sont ceux de twm ;
- la fermeture d'une fenêtre n'a pas de bouton : on la ferme depuis l'application.

## v0.44 (les gros essais d'endurance)

**LexCore tient sous une charge graphique, avec des allers-retours par le Portail.** C'est l'idée d'Alex. Six programmes sont à l'écran en même temps : Xorg, ico, xclock, xeyes, deux xterm qui travaillent sans arrêt, et le Bloc-notes de Wine. Pendant ce temps, l'essai lance des `.exe` par le Portail, tour après tour. À chaque retour, il photographie l'écran et vérifie qu'il n'est ni noir ni figé.

![Le gros essai d'endurance : le Bloc-notes, ico, xclock, xeyes et deux xterm](docs/v0.44-endurance-x.png)

- **La charge** (`make test-endurance-x MINUTES=…`, `outils/endurance-x.sh`) :
  - **ico**, un polyèdre qui tourne sans arrêt, **xclock** (une aiguille par seconde) et **xeyes**. Ils viennent du paquet `x11-apps` de Debian, vérifié comme Xorg (SHA-256). Avec lui, la liste passe de 102 à 108 paquets ; `man-db`, qui ne sert qu'aux pages de manuel, est ignoré ;
  - **deux xterm** : l'un liste `/usr/share/X11` en boucle, l'autre affiche `/proc/meminfo` chaque seconde. Ils lancent des processus sans arrêt ;
  - **le Bloc-notes de Wine**, ouvert pendant tout l'essai.
- **Les allers-retours par le Portail** : à chaque tour, `bonjour.exe` (et `cmd.exe` un tour sur cinq) part par le Portail vers Wine, sous l'utilisateur `wine`, et doit revenir avec le code 0.
- **À chaque retour, une photo de l'écran** (`outils/photo-endurance-x.py`) doit montrer :
  - un écran **pas noir** : plus d'un quart des points allumés ;
  - un écran **qui bouge** : ico et l'aiguille de xclock ont changé depuis la photo d'avant ;
  - le **Bloc-notes toujours là**.
- **La mémoire libre** (`MemFree`, lue dans `/proc/meminfo` à chaque tour) baisse un peu au début : les xterm remplissent leur historique et Wine s'installe. Ensuite, elle ne doit plus bouger : sur la deuxième moitié des tours, au plus 1 Mo de baisse. Une fuite, elle, la fait baisser à chaque tour.
- **La fin est propre**, comme on éteint une machine : les applications s'arrêtent, puis Wine, puis Xorg, puis `sync`. e2fsck vérifie ensuite le disque, et aucun programme ni le noyau ne doit avoir planté.
- **Sur GitHub**, l'endurance de nuit a un troisième travail : `make test-endurance-x`, 30 minutes. Les photos sont jointes au journal.
- **Le film est remis à plus tard** : un lecteur vidéo serait trop lourd sous QEMU sans KVM. L'animation continue d'ico joue ce rôle pour l'instant.

**Résultat (5 minutes, sous WSL, dernier essai avant la version) :** 16 allers-retours par le Portail (dont 4 fois `cmd.exe`), tous avec le code 0, et 16 photos justes. La mémoire libre est passée de 553 456 Ko à 553 060 Ko, par marches de 132 Ko, puis n'a plus bougé du tour 9 au tour 16. Sur la deuxième moitié, la baisse est de 132 Ko. Aucun plantage, et e2fsck est propre.

**Contre-épreuves :**
- **une vraie fuite dans le noyau** : `pages_detruire_espace` ne rend plus le répertoire de pages d'un processus (4 Ko perdus par processus). La mémoire libre baisse alors à chaque tour, de 2 288 Ko sur la deuxième moitié, et l'essai tombe. Les essais du noyau au démarrage la voient aussi ;
- une fuite plus grosse (les tables de pages aussi) : le Bloc-notes ne s'ouvre plus du tout, et l'essai tombe ;
- un écran figé (deux fois la même photo) : ico et xclock tombent ;
- un écran noir : « pas noir » et le Bloc-notes tombent ;
- une photo sans Bloc-notes (celle de xterm) : la vérification du Bloc-notes tombe.

**Erreurs trouvées en chemin :**
- au premier essai, QEMU était coupé pendant que Xorg, les applications et Wine avaient encore des fichiers ouverts, et e2fsck trouvait des erreurs. C'est comme débrancher un vrai PC (LexCore libère ces fichiers au démarrage suivant). L'essai arrête maintenant chaque programme, puis fait `sync`, et e2fsck est propre ;
- ma première règle pour la mémoire comparait le tour 2 et le dernier, à 4 Mo près. La fuite d'une page par processus la faisait tomber de justesse (4 616 Ko), et c'était trop fragile. La règle sur la deuxième moitié donne une marge nette : de 0 à 132 Ko sans fuite, 2 288 Ko avec, pour un seuil de 1 Mo.

**Limites honnêtes :**
- pas de film pour l'instant (voir plus haut) ;
- sous QEMU sans KVM, un tour prend environ 18 secondes : 5 minutes font une quinzaine d'allers-retours, 30 minutes une centaine ;
- `ps` et `killall` ne marchent pas encore : le `/proc` de LexCore ne liste pas les processus. L'essai garde donc le numéro de chaque programme qu'il lance ;
- la mémoire est suivie par `MemFree`, à 4 Ko près, mais seulement au bout de chaque tour, pas à l'octet près comme l'endurance du noyau ;
- c'est l'écran de QEMU. Sur un vrai PC, un écran noir vient souvent du pilote de la vraie carte graphique : c'est pour l'étape 4b.

## v0.43 (le Bloc-notes de Wine sous X)

**Le Bloc-notes de Windows s'ouvre sous X, sur LexCore.** C'est `notepad.exe`, le Bloc-notes de Wine, lancé par le Portail. Wine dessine sa fenêtre par son pilote X11 (`winex11`), Xorg l'affiche sur `/dev/fb0`, et ce qu'on tape au clavier s'y écrit. Wine tourne toujours sous l'utilisateur `wine`, dans son enclos.

![Le Bloc-notes de Wine sous X, sur LexCore](docs/v0.43-bloc-notes.png)

- **Un seul Wine, avec X** (`wine/construire.sh`) : Wine 10.0 est recompilé avec X11 et FreeType. Le reste ne change pas : pas de son, pas d'OpenGL, ni Vulkan.
  - FreeType est le seul moteur de polices de Wine 10, même pour ses propres polices bitmap (`.fon`). Sans lui, Wine ne mesure pas le texte, et la barre d'état du bureau sortait haute de 6 750 345 pixels ;
  - le script recommence la configuration quand ses options changent, et il s'arrête si X11 ou FreeType manquent (`config.h`) ;
  - il faut maintenant `libx11-dev:i386`, `libxext-dev:i386` et `libfreetype-dev:i386` sur la machine qui construit. Les bibliothèques elles-mêmes (`libX11`, `libXext`, `libfreetype`) étaient déjà sur le disque, avec Xorg.
- **Le pilote graphique de Wine** (`/etc/wine/user.reg`) : `"Graphics"="x11,null"`. Avec un `DISPLAY`, Wine prend X. Sans X, il prend le pilote vide, et `bonjour.exe` et `cmd.exe` marchent comme avant.
- **L'enclos s'ouvre juste assez** (`src/enclos.c`) : Wine peut lire `/usr/lib32`, `/usr/lib/i386-linux-gnu` et `/usr/share/X11`, pour charger `libX11` et lire la description du clavier. Tout le reste de `/usr` lui reste invisible, et il ne peut écrire nulle part hors de son dossier.
- **La glibc du disque ne dépend plus de l'hôte** : `gcc -m32` prend le chargeur de `libc6-i386` (qui cherche dans `/lib32`) ou celui de `libc6:i386` (qui cherche dans `/lib/i386-linux-gnu`), selon les paquets installés. Le lien `/lib/i386-linux-gnu → /lib32` leur fait trouver la même glibc.

**Essais :**
- **`make test-wine`** a une troisième partie. Sur le disque avec le dossier de Wine, en `-snapshot` :
  - Xorg démarre, puis `notepad.exe` par le Portail ;
  - l'essai photographie l'écran jusqu'à voir la fenêtre (au plus 20 minutes) : la barre de menus grise, et dessous une zone de texte blanche et vide, d'au moins 570 × 300 pixels (`outils/photo-blocnotes.py`) ;
  - le clavier de QEMU tape `bonjour quebec` : sur la photo suivante, le texte est dessiné dans le Bloc-notes ;
  - aucun programme ni le noyau ne doit planter.
- Les deux premières parties (`bonjour.exe`, `cmd.exe`, l'enclos) roulent toujours sans X : elles vérifient que Wine marche encore sans `DISPLAY`.

**Contre-épreuves :**
- quand l'enclos ne laisse plus lire `/usr/lib32` ni `/usr/lib/i386-linux-gnu`, Wine ne trouve plus `libX11` et prend le pilote vide : la fenêtre du Bloc-notes ne vient pas, et `make test-wine` tombe ;
- sans frappe au clavier (deux fois la même photo), la vérification du texte tombe (20 → 20 pixels sombres) ;
- sur la photo de xterm (`make test-x`), la vérification de la fenêtre du Bloc-notes tombe : elle ne prend pas n'importe quelle fenêtre blanche ;
- sans le lien `/lib/i386-linux-gnu`, `wine` ne trouve plus `libc.so.6` et `wineboot` ne démarre pas. C'est la panne vue en chemin (voir plus bas).

**Erreurs trouvées en chemin :**
- en installant les en-têtes 32 bits, apt a changé le chargeur que prend `gcc -m32`. Le nouveau cherchait la glibc dans `/lib/i386-linux-gnu`, absent du disque, et `wineboot` ne démarrait plus : `test-wine` est tombé tout de suite. Le lien vers `/lib32` règle les deux cas ;
- j'avais choisi « les polices bitmap de Wine, sans FreeType ». En suivant la hauteur folle de la barre d'état dans le code de Wine (`systray.c`, puis `GetSystemMetrics`, puis `font.c`), j'ai trouvé que Wine 10 n'a aucun moteur de polices sans FreeType. J'ai demandé à Alex avant de l'ajouter.

**Limites honnêtes :**
- pas de gestionnaire de fenêtres : le Bloc-notes n'a pas de barre de titre, on ne peut pas déplacer sa fenêtre, et le clavier va à la fenêtre sous le pointeur ;
- les polices sont celles de Wine (bitmap et ses polices de remplacement) : pas de fontconfig, donc Wine ne voit pas les polices de X ;
- le Bloc-notes met plusieurs minutes à s'ouvrir sous QEMU (TCG, sans KVM), parce que Wine démarre ses services ;
- Wine prévient qu'il ne trouve ni son nom d'hôte (pas de réseau) ni le service RPC (`RpcSs`) : le Bloc-notes s'en passe ;
- enregistrer un fichier n'a pas encore d'essai.

## v0.42 (le serveur X : Xorg, xterm, la souris et le clavier)

**LexCore fait tourner le vrai serveur X.** C'est Xorg 21.1 de Debian 13 (trixie, i386), sans une ligne changée. Il dessine sur `/dev/fb0`, lit la souris sur `/dev/input/event0` et le clavier sur `/dev/input/event1`. Dans sa fenêtre, **xterm** ouvre un shell BusyBox sur un pseudo-terminal. Le pointeur suit la souris, et ce qu'on tape au clavier s'écrit dans xterm.

![Xorg et xterm sur LexCore](docs/v0.42-xterm.png)

- **Les paquets viennent de Debian, vérifiés** (`outils/xorg-paquets.py`, `xorg/paquets.txt`) :
  - l'index est pris sur snapshot.debian.org à une date fixe, et sa signature est vérifiée par `gpgv` avec la clé des archives Debian ;
  - les dépendances sont résolues, ce qui donne 102 paquets (Xorg, fbdev, evdev, xkb, xterm, polices…). Chacun est vérifié par sa taille et son empreinte SHA-256 avant d'être ouvert par `dpkg-deb` ;
  - la glibc reste celle de l'hôte (`libc6-i386`, dans `/lib32`). Les autres bibliothèques vont dans `/usr/lib/i386-linux-gnu`, que le lien `/usr/lib32` rend visible au `ld.so` ;
  - `xorg/preparer.sh` indexe les polices (`fonts.dir`, `fonts.alias`) et pose la configuration `xorg/xorg.conf` : écran fbdev, souris et clavier evdev, disposition canadienne-française (`ca`).
- **Ce que le noyau a appris pour X :**
  - **les terminaux virtuels** : `/dev/tty0`, `/dev/tty1`, `/dev/tty` et `/dev/console`, avec `VT_OPENQRY`, `VT_GETSTATE`, `VT_ACTIVATE`, `VT_WAITACTIVE`, `VT_GETMODE`, `VT_SETMODE`, `KDGKBMODE` et `KDSKBMODE`. Sans `/dev/tty0`, Xorg ne prenait jamais l'écran ;
  - **le clavier cède sa place** : quand X met le clavier en `K_OFF`, la console ne reçoit plus rien. Quand X s'arrête, elle le reprend ;
  - **`FBIOPUTCMAP`** est accepté, comme sous Linux en couleurs vraies ;
  - **`epoll` accepte la souris et le clavier.** Avant, le fil de lecture de Xorg se faisait refuser `/dev/input/event0` (`EPERM`), et le pointeur ne bougeait pas ;
  - **`link` et `linkat`** (les liens durs) : Xorg en fait un pour son verrou `/tmp/.X0-lock` ;
  - **un faux `/sys`** pour `fbdevhw`, qui refuse un `/dev/fb0` sans `/sys/class/graphics/fb0/device/subsystem` (comme sur une machine EFI : `platform`, pas PCI).
- **Les pseudo-terminaux** (`src/pty.c`) : `/dev/ptmx` et `/dev/pts/N`, comme Linux. Ils marchent avec `posix_openpt`, `grantpt`, `unlockpt` et `ptsname` (`TIOCGPTN`, `TIOCSPTLCK`, verrouillé à la création). Entre les deux bouts, une discipline de ligne :
  - `ICRNL`, l'écho, le mode ligne avec l'effacement (`VERASE`, `VKILL`, `VWERASE`) et Ctrl+D. En mode ligne, une lecture rend au plus une ligne ;
  - Ctrl+C, Ctrl+\ et Ctrl+Z envoient leur signal au groupe au premier plan ;
  - `ONLCR` à la sortie ;
  - la taille de fenêtre (`TIOCSWINSZ` envoie `SIGWINCH`), et le terminal de contrôle (`TIOCSCTTY`, `TIOCSPGRP`, `TIOCGSID`) ;
  - sous xterm, `/dev/tty` est le pseudo-terminal de la session. Sans ça, le shell de xterm se serait mis en pause tout seul (`SIGTTIN`) ;
  - quand le maître se ferme, l'esclave lit la fin et reçoit `SIGHUP`. Quand le dernier esclave se ferme, le maître lit `EIO`.
- **Le clavier en evdev** (`src/touches.c`, `/dev/input/event1`, 13:65) :
  - les codes PS/2 (jeu 1) deviennent des codes de touche Linux : enfoncée (1), répétée (2) ou relâchée (0), puis `SYN_REPORT` ;
  - les touches précédées de `E0` ont leur table : flèches, pavé de navigation, Ctrl et AltGr de droite, touches Windows, menu ;
  - il répond aux questions d'evdev (`EVIOCGBIT`, `EVIOCGKEY`, `EVIOCGREP`…) ;
  - seules les touches venues du vrai clavier y passent : les essais du démarrage n'y laissent pas de touche « enfoncée ». Comme la souris, il est invisible dans un enclos qui ne le nomme pas.

**Essais :**
- **`make test-x`** (dans `make test`) démarre Xorg et xterm dans QEMU (512 Mo), puis :
  - il photographie l'écran : le fond tramé de X couvre l'écran, la fenêtre de xterm est ouverte, et le pointeur est au centre ;
  - il fait bouger la souris de QEMU : sur la photo suivante, le pointeur a quitté le centre ;
  - il tape `touch quebec` + Entrée avec le clavier de QEMU (`sendkey`) : la ligne est dessinée dans xterm, et le shell de xterm a vraiment créé `/quebec` ;
  - le journal de Xorg ne doit avoir aucune erreur de fbdev ou d'evdev.
- **`/bin/pty`** (gcc + glibc, comme xterm) fait 14 vérifications : `ptsname`, le verrou, `stat` (majeur 136), l'écho, `ONLCR`, le mode ligne et l'effacement, Ctrl+C, `/dev/tty`, `TIOCGWINSZ`, `EIO` et la disparition de `/dev/pts/N`. Il roule aussi dans l'endurance.
- **Dans le noyau**, le clavier evdev reçoit une touche enfoncée, répétée et relâchée, une flèche (`E0`), et des octets à ignorer.
- **`/bin/fichiers`** essaie les liens durs : même inode, 2 liens, `EEXIST`, `EPERM` pour un dossier, et 1 lien après `unlink`.

**Contre-épreuves :**
- sans `ONLCR` dans le pty, 3 vérifications de `/bin/pty` tombent ;
- quand une lecture en mode ligne peut rendre plusieurs lignes, 3 vérifications de `/bin/pty` tombent ;
- avec un mauvais code pour la flèche du haut, l'essai du clavier evdev tombe ;
- quand `epoll` refuse de nouveau la souris et le clavier, `make test-x` tombe sur 3 points : le pointeur ne bouge plus, la ligne n'est pas dessinée, et `/quebec` n'est pas créé ;
- quand `link` n'augmente pas le compte de liens, `/bin/fichiers` tombe.

**Erreurs trouvées en chemin :**
- le disque gardait l'ancien `xorg.conf`, qui n'était copié qu'une fois. Le Makefile le recopie maintenant à chaque construction du disque ;
- les essais du clavier au démarrage laissaient des touches « enfoncées » dans `/dev/input/event1`, et X prenait ensuite la vraie frappe pour une répétition : il manquait des lettres. Seul le vrai clavier va maintenant à evdev ;
- ma première version du pty rendait plusieurs lignes d'un coup en mode ligne. `/bin/pty` a passé seul, puis il est tombé dans `make test`, sous la charge. L'essai envoie maintenant les deux lignes d'un seul coup, pour que le défaut se voie à chaque fois, et la lecture s'arrête au premier saut de ligne, comme sous Linux ;
- mon essai photo supposait un tramé de 2 pixels, alors que celui de X fait 4 × 4 pixels. C'est l'essai qui a été corrigé.

**Limites honnêtes :**
- pas de gestionnaire de fenêtres : les fenêtres n'ont ni bordure ni barre de titre, et le clavier va à la fenêtre sous le pointeur ;
- pas d'accélération (ni DRI ni GLX) : Xorg dessine en mémoire (ShadowFB), puis recopie sur `/dev/fb0` ;
- pas de D-Bus, de udev ni de logind : les périphériques sont écrits dans `xorg.conf` (`AutoAddDevices` désactivé) ;
- un seul terminal virtuel : pas de Ctrl+Alt+F2 ;
- les pseudo-terminaux ne connaissent ni `VMIN`/`VTIME` ni le mode paquet (`TIOCPKT`) ;
- xterm prévient « locale not supported » : la glibc de LexCore n'a pas de locales ;
- Xorg démarre en environ une minute sous QEMU (TCG, sans KVM) ;
- les paquets de Debian gardent leurs licences, dans `/usr/share/doc/*/copyright` sur le disque de LexCore.

## v0.41 (la souris : PS/2, /dev/input/mice et evdev)

**LexCore a maintenant une souris.** C'est la souris PS/2 : le port auxiliaire du contrôleur clavier i8042, sur l'IRQ 12. QEMU en a une, et la plupart des PC l'imitent, même avec une souris USB. Le noyau ne dessine pas de pointeur : il donne les mouvements aux programmes, comme Linux. Le pointeur viendra avec le serveur X.

- **Au démarrage**, le noyau allume le port auxiliaire et met la souris en réglages par défaut. Il essaie ensuite la « séquence magique » IntelliMouse : si la souris répond 3, elle a une roulette et envoie des paquets de 4 octets. Sans souris, le port est refermé et le clavier marche comme avant.
- **Le paquet PS/2 est décodé** : les boutons gauche, droit et milieu, les déplacements sur 9 bits signés, et la roulette. Un paquet en débordement est jeté. Un octet perdu (sans le bit 3) est ignoré jusqu'au prochain début de paquet.
- **`/dev/input/mice`** (13, 63) donne des paquets de 3 octets, comme `mousedev` de Linux : le haut est positif, et les déplacements sont bornés à ±127.
- **`/dev/input/event0`** (13, 64) donne de l'evdev, ce que lisent X et libinput : des `struct input_event` de 16 octets (`REL_X`, `REL_Y` vers le bas, `REL_WHEEL` vers le haut, `BTN_LEFT/RIGHT/MIDDLE`, puis `SYN_REPORT`), à l'heure réelle. Il répond aussi aux questions de libinput : `EVIOCGVERSION`, `EVIOCGID` (bus i8042), `EVIOCGNAME`, `EVIOCGBIT`, `EVIOCGKEY`, `EVIOCGPROP`, `EVIOCGRAB`.
- **Comme sous Linux, chaque lecteur voit tous les événements** : chaque descripteur ouvert garde sa place dans l'anneau. `read` attend, ou rend `EAGAIN` avec `O_NONBLOCK`. `poll`, `select` et `epoll` marchent.
- **L'enclos :** la souris est invisible dans un enclos, même s'il permet `/dev`, sauf s'il nomme exactement `/dev/input/mice` ou `/dev/input/event0`. Comme pour l'écran, Wine ne la voit pas sans permission.

**Essais (dans `make test`) :**
- **dans le noyau**, de faux paquets passent par le vrai chemin, grâce à la commande 0xD3 du contrôleur (« comme si la souris l'envoyait ») et l'IRQ 12 : un octet perdu, un bouton, dx +5, dy −2, la roulette, puis dx −200 (borné à −127 dans `mice`). Les deux fichiers donnent exactement les octets et événements attendus, puis `EAGAIN` ;
- **`/bin/souris`** (un programme Linux, gcc + glibc) pose les questions de libinput, puis attend par `poll`. Pendant ce temps, l'essai fait bouger la vraie souris de QEMU par son moniteur (`mouse_move`, `mouse_button`). Les sommes doivent être justes des deux côtés : 30 à droite, 20 vers le bas, le bouton gauche enfoncé puis relâché, et un cran de roulette. L'enclos est vérifié aussi.

**Contre-épreuves :** avec la roulette inversée, l'essai du noyau et `/bin/souris` tombent. Avec un enclos qui laisse voir la souris, les deux essais de l'enclos tombent. Sans la resynchronisation sur un octet perdu, tous les paquets se décalent, et 6 essais tombent.

**Une erreur d'essai trouvée en chemin :** j'avais supposé que `mouse_move 0 0 1` de QEMU était un cran vers le bas. C'est vers le haut, et le noyau donnait déjà la bonne réponse (+1, comme Linux). C'est l'attente de l'essai qui a été corrigée, pas le pilote.

**Limites honnêtes :**
- seulement PS/2 : pas encore d'USB (une souris USB marche seulement si le BIOS l'imite en PS/2) ;
- `/dev/input/mice` reste en mode 3 octets : les commandes écrites par un programme (mode ImPS/2) sont ignorées, sans réponse `FA` ;
- pas de `SYN_DROPPED` : un lecteur très en retard perd les plus vieux événements sans le savoir ;
- pas de 5 boutons (Explorer), pas de pavé tactile, pas d'accélération : c'est le travail de X ou de libinput ;
- essayé seulement sous QEMU.

## v0.40 (l'écran graphique : la console en pixels, et /dev/fb0)

![LexCore v0.40 : la console graphique en 1024 x 768, police Terminus](docs/v0.40-console.png)

**LexCore démarre maintenant en graphique**, en 1024 x 768, 32 bits. Ce n'est pas un pilote de carte vidéo : GRUB prépare l'écran (par VBE sur un PC BIOS, par GOP sur un PC UEFI) et le donne au noyau par Multiboot. Le noyau l'utilise tel quel.

- **Tous les essais démarrent par GRUB**, depuis un CD (`build/lexcore.iso`, fabriqué par `outils/iso.sh`), comme sur un vrai PC. `make run` aussi.
- **La console est dessinée en pixels** avec la police **Terminus** (8 x 16), soit 128 x 48 cases. Les accents français ont leur vrai glyphe : é è à ç ô É À Ç œ Œ « ». Tout le reste marche comme avant : couleurs ANSI, défilement, curseur, barre d'état orange, `vi`, `less`. `TIOCGWINSZ` annonce la nouvelle taille.
- **Rapide et sans relire la mémoire vidéo.** Une tâche `ecran` redessine 25 fois par seconde, seulement les lignes qui ont changé, dans un tampon en RAM. Les lignes sont ensuite recopiées à l'écran, en tenant compte du pas (octets par ligne). Un défilement est une simple copie de mémoire. En cas de panique, l'écran est dessiné tout de suite.
- **`/dev/fb0`, comme sous Linux** : `FBIOGET_VSCREENINFO`, `FBIOGET_FSCREENINFO`, `mmap` (`MAP_SHARED` seulement), `read`, `write`, `lseek`. `KDSETMODE KD_GRAPHICS` fait taire la console pendant qu'un programme dessine ; `KD_TEXT` la fait tout redessiner.
- **L'enclos :** `/dev/fb0` reste invisible dans un enclos, même s'il permet `/dev`, sauf si la liste nomme exactement `/dev/fb0`. Wine ne voit donc pas l'écran sans permission.
- **Jamais d'écran noir.** Sans écran graphique, ou avec un format inconnu, LexCore reste en mode texte VGA et écrit pourquoi dans le journal (le journal va toujours au port série). L'option `ecran=texte` force le mode texte. Dans ce cas, `outils/iso.sh` démarre une copie du noyau dont l'en-tête ne demande pas de graphique : une fois GRUB passé en graphique, le mode texte VGA ne revient plus.
- **`/bin/dessin`** est un petit programme Linux (gcc + glibc). Il dessine un dégradé plein écran et un carré orange de 200 x 200 au centre :

![/bin/dessin : un dégradé et le carré orange](docs/v0.40-dessin.png)

**Essais (dans `make test`) :**
- dans le noyau : la console couvre tout l'écran ; le « L » de la barre est en pixels orange ; 14 accents ont chacun leur glyphe ; en `KD_GRAPHICS` la console se tait, en `KD_TEXT` elle redessine tout ;
- `/bin/dessin` : l'enclos cache `/dev/fb0`, puis l'ouvre quand il est nommé ; les ioctl, `mmap`, `read` et `write` relisent les bons pixels ; `MAP_PRIVATE` est refusé ; 300 ms plus tard, la console n'a pas effacé le carré ;
- **deux photos de l'écran** (`screendump` de QEMU), vérifiées par `outils/photo.py`. Sur la première : l'écran n'est pas noir, la barre orange est en haut, « LexCore » s'y lit point par point, et une ligne connue avec ses accents se lit à l'écran. Sur la deuxième : le carré orange est au centre, et le dégradé est exact autour du carré et aux quatre coins ;
- **`make test-texte`** fait deux démarrages, l'un avec QEMU `-kernel` (aucun écran graphique), l'autre par GRUB avec `ecran=texte`. Les deux restent en mode texte et passent tous les essais. `test-pio`, `test-panne` et `test-wine` démarrent aussi sans écran graphique.

**Contre-épreuves :** avec un pas faux (64 octets de trop par ligne), 4 vérifications des photos tombent : la barre, le texte, le carré et le dégradé. Avec un enclos qui laisse voir `/dev/fb0`, l'essai de l'enclos tombe.

**Deux bogues trouvés en chemin :**
- La structure Multiboot avait 2 octets de bourrage oubliés avant les couleurs. Les masques étaient donc lus de travers, et l'écran était refusé.
- Un dessin de la console déjà commencé pouvait finir *après* `KD_GRAPHICS` et effacer le carré du programme. `KDSETMODE` attend maintenant la fin du dessin en cours.

**Limites honnêtes :**
- seulement 32 bits par pixel, en couleurs directes (pas de 24 ou 16 bits, pas de palette) ;
- la mémoire vidéo est en mode « sans cache », pas encore en *write-combining* (il faudrait la PAT) ; la tâche d'affichage ne recopie que les lignes changées pour compenser ;
- pas de changement de mode (`FBIOPUT_VSCREENINFO` refuse tout autre mode), pas de double tampon, pas de souris, pas de serveur graphique : c'est pour la suite ;
- les essais ne tournent que sous QEMU (carte std-vga) ; aucun vrai PC n'a encore été essayé.

**Police :** Terminus Font, Copyright © 2010 Dimitar Toshkov Zhekov, sous **SIL Open Font License 1.1** (fichier `polices/Uni2-Terminus16.psf`, tiré du paquet `console-setup-linux` de Debian ; licence dans [`polices/LICENCE-OFL.txt`](polices/LICENCE-OFL.txt)).

## v0.39 (une horloge dans le coin, comme sur un Mac)

![LexCore v0.39 : la barre d'état en haut de l'écran](docs/v0.39-horloge.png)

**La ligne du haut de l'écran est maintenant une barre d'état** : « LexCore » à gauche, la date et l'heure à droite (`dim. 20 déc.  13:22`), en orange sur noir, le thème de LexOS. Elle remplace le compteur du temps depuis le démarrage.

- **Jours et mois abrégés en français, format 24 h.** La barre est redessinée seulement quand la minute change : rien ne scintille.
- **La ligne est réservée.** Le texte des programmes défile dessous et ne l'écrase jamais. Les séquences ANSI (`ESC [ H`, `J`, `S`, `T`, `ESC M`, la réponse de position) comptent à partir de la ligne sous la barre, et `TIOCGWINSZ` annonce 24 lignes (25 sans la barre) : `vi` et `less` s'ajustent tout seuls.
- **La barre ne va pas au port série** : les essais qui lisent le série ne voient aucune différence.
- **L'heure locale** (nouveau `src/heure.c`) : fuseau America/Toronto. L'heure avancée va du 2e dimanche de mars (7 h UTC) au 1er dimanche de novembre (6 h UTC). La base vient de l'horloge CMOS, puis avance avec l'horloge du noyau (étalonnée par le TSC). Le noyau garde l'heure en UTC, comme Linux ; seul l'affichage passe à l'heure locale.
- **Options de démarrage** : `cmos=utc` (par défaut, comme QEMU et Linux) ou `cmos=local` (un PC réglé à l'heure locale, comme sous Windows) ; `horloge=non` démarre sans la barre.
- **Commande du shell** : `horloge on`, `horloge off`, ou `horloge` pour voir l'état.

**Essais (dans `make test`) :**
- 9 dates connues, comparées aux valeurs de la base des fuseaux de Debian : fin d'année, 29 février 2028, les deux changements d'heure de 2026 et de 2027 (`dim. 8 mars  01:59` puis `03:00` ; `dim. 1 nov.  01:59` puis `01:00`) ;
- `cmos=local` revient bien à l'heure UTC, même pour l'heure doublée de novembre et le trou de mars ;
- deux lectures à 61 s d'écart montrent des minutes différentes ;
- la barre est en haut, orange sur noir, avec l'heure de l'horloge ;
- `seq 1000` (BusyBox) écrit 1000 lignes : la barre reste intacte, et les lignes 1 à 23 montrent exactement 978 à 1000.

**Contre-épreuves :** avec une mauvaise règle (le 1er dimanche de mars au lieu du 2e), l'essai des dates tombe (`02:59` au lieu de `01:59`). Avec un défilement qui part de la ligne 0, l'essai des 1000 lignes tombe.

## v0.38 (réveil plus rapide : une tâche qui se réveille passe devant)

**Avant :** l'ordonnanceur était un simple tourniquet. Une tâche qui se réveillait (fin d'un `sleep`, un octet dans un tube, un signal) passait après toutes les tâches prêtes, 10 ms chacune.

**Mesuré avant**, avec le nouveau programme `/bin/reveil` (six enfants qui calculent sans jamais dormir) :
- un `nanosleep` de 10 ms finissait **50 ms en retard** ;
- un aller-retour d'un octet par deux tubes prenait **60 ms**.

**Maintenant, comme Linux,** une tâche qui vient de se réveiller passe devant celles qui calculent. Deux détails comptent :
- **Le tourniquet garde sa place.** Une tâche qui passe devant ne vole pas le tour de celle qu'elle double. Le premier essai l'a montré : sans ça, quelques tâches réveillées à chaque tic affamaient pour toujours une tâche prête placée juste après elles. L'enfant d'un ping-pong ne tournait presque plus (220 allers-retours au lieu de plus de 5 000).
- **Personne n'est affamé.** Une tâche n'est « réveillée » que jusqu'à ce qu'elle tourne. Interrompue par l'horloge, elle reprend sa place au tourniquet comme les autres.

**Mesuré après** (`/bin/reveil`, dans `make test`) :

| | avant | après |
|---|---|---|
| retard d'un `nanosleep` de 10 ms, 6 calculateurs | 50 ms | 10 ms au pire (la précision du tic) |
| aller-retour par deux tubes, 6 calculateurs | 60 ms | moins de 1 ms |
| ping-pong par tubes + 1 calculateur, 500 ms | — | environ 5 500 allers-retours (la moitié de sa vitesse seul), le calculateur garde 45 % |
| ronde de 3 tâches, 2 jetons + 1 calculateur, 2 s | — | le calculateur garde 49 % |

`/bin/reveil` roule aussi dans la tournante de l'endurance (seul, comme `/bin/minuteries` : il amène sa propre charge).

**Contre-épreuves :**
- l'ancien ordonnanceur rate l'essai (50 et 60 ms) ;
- sans le curseur du tourniquet, le ping-pong est affamé (205 à 824 allers-retours au lieu de 5 000 et plus).

**Un vieux bogue dormant trouvé en chemin :** les tâches étaient créées sans mettre leur structure à zéro. Trois champs (`attend_es`, `attend_cle`, `vfork`) gardaient ce qui traînait dans la mémoire. Quand la structure a grandi, la tâche 0 a reçu un `attend_es` de 4. Elle se croyait en attente d'une entrée/sortie, et son simple sommeil était coupé par la fin de n'importe quelle tâche. L'essai « tâches terminées : retirées de la liste » a raté à cause de ça. Toute la structure est maintenant mise à zéro à la création.

**Une idée essayée puis enlevée :** une « charge » à la manière de Linux (CFS), pour empêcher un groupe de tâches qui se réveillent sans arrêt d'affamer un calculateur. Sa contre-épreuve n'a rien montré : sans elle aussi, le calculateur garde sa part, grâce au curseur. Du code qui ne prouve rien n'a pas sa place. L'essai de la ronde reste, pour le voir si ça change un jour.

**Erreur de ma part, corrigée :** la première version de `/bin/reveil` bloquait LexCore. L'enfant « écho » gardait ouvert le bout d'écriture de son propre tube : il n'avait jamais de fin de fichier, et Linux bloquerait pareil. Il le ferme maintenant.

**Limites honnêtes :**
- La précision reste le tic de 10 ms : un `sleep` peut finir jusqu'à 10 ms après l'heure demandée.
- Pas de priorités (`nice`) ni de vrai partage pondéré comme le CFS de Linux : chaque tâche prête a son tour, et celles qui se réveillent passent devant une fois.
- Une tâche réveillée par un tube attend que la tâche en cours cède ou que le tic arrive : pas de préemption immédiate au réveil.

### v0.37 : ext2 se protège, après une erreur d'écriture, lecture seule

**Le trou, trouvé en v0.36 :** quand le disque refusait une écriture, ext2 remontait l'erreur au programme, puis **continuait d'écrire**. Or une opération restée à moitié faite laisse le disque incohérent : une carte dit « pris » et aucun inode ne le sait, ou l'inverse. Écrire par-dessus pouvait tout mêler.

**Maintenant, comme Linux (`errors=remount-ro`) :**
- À la première écriture refusée, ext2 **passe en lecture seule** et l'écrit dans le journal : « ext2 : le disque a refusé une écriture ; ext2 passe en lecture seule pour ne pas l'abîmer ».
- L'opération en cours rend **EIO**. Ensuite, tout ce qui modifierait le disque rend **EROFS** (« Read-only file system ») : créer, écrire, couper, supprimer, renommer, dater, changer les droits ou le propriétaire, faire un lien, et ouvrir un fichier pour écrire.
- **La lecture continue**, et les programmes tournent toujours.
- Ce qui n'était qu'en mémoire (blocs retenus, cache, compteurs) est oublié et relu du disque : on voit ce qui y est **vraiment**, pas une écriture qui n'est jamais arrivée.
- L'erreur est notée dans le superbloc (état « avec erreurs »), si le disque l'accepte encore : au prochain passage, e2fsck vérifie tout.
- Seul un redémarrage rend l'écriture, même si le disque remarche entre-temps.

**L'essai :** `make test-panne` (roulé par `make test`) démarre LexCore sur une **copie** du disque avec `essais=panne`. Une seule écriture du disque est refusée exprès, puis le disque remarche. Vérifié :
- l'écriture touchée rend EIO, et ext2 est en lecture seule ;
- ensuite, huit sortes de modification rendent EROFS ;
- `/tmp/panne` contient ce qui était écrit avant, rien de l'écriture refusée ;
- `cat` lit encore, alors que `touch` et `sh -c "echo x > fichier"` reçoivent « Read-only file system » ;
- le superbloc dit « clean with errors » ;
- e2fsck ne trouve aucun dégât.

**Contre-épreuve :** sans le passage en lecture seule, **4 essais sur 5 échouent**. ext2 continue d'écrire : le fichier est coupé, supprimé, et `touch` réussit.

**Limites honnêtes :**
- Une **lecture** refusée rend seulement EIO, sans passer en lecture seule (comme Linux) : rien n'a été changé sur le disque.
- Il n'y a pas de journal (ext3/ext4) : ext2 ne peut pas défaire une opération à moitié faite, seulement arrêter d'empirer les choses. e2fsck répare au prochain passage.
- Un fichier effacé, encore ouvert au moment de la panne, reste sur le disque : e2fsck le libérera.

### v0.36 : l'endurance avec Wine, et deux bogues qu'elle a trouvés

**La 2e partie de l'endurance :** `make test-endurance-wine MINUTES=20` roule comme `make test-endurance`, mais sur un disque avec Wine et son dossier préparé. Au 1er tour, puis un tour sur cinq, **`bonjour.exe` (par le Portail) et `cmd.exe` démarrent en même temps**, deux clients du même `wineserver`, pendant que les trois `/bin/endurance` tournent. Après chaque tour, le noyau attend que tout le monde soit parti (`wineserver` reste quelques secondes après son dernier client), au plus une minute, puis mesure sa mémoire comme avant. GitHub la roule chaque nuit, sur une 2e machine, à côté de l'endurance Linux.

**Ce qu'elle a trouvé dès la première fois :** 1 tour Wine raté sur 31. Pour le voir plus souvent, quatre LexCore en parallèle ne faisaient que des tours Wine : **32 ratés sur 181**. En cherchant, deux bogues différents sont sortis.

### Bogue 1 : `wineserver` enfermé dans l'enclos du premier programme

**Ce qu'on voyait :** Wine refusait `bonjour.exe` (« Application could not be started ») et se rabattait sur `start.exe`. Le journal de Wine (`WINEDEBUG`) et une trace temporaire de tous les appels système ont montré qui disait non : `wineserver` faisait `openat(".../dosdevices/z:/bin/bonjour.exe")` et recevait « fichier introuvable », alors que `bonjour.exe` venait de voir ce même fichier.

**La cause :** chaque programme Windows tourne dans un enclos qui ne montre que Wine et **son propre `.exe`**. Tous les programmes de l'utilisateur wine partagent un seul `wineserver`, et c'est lui qui ouvre leurs fichiers. Il naît dans l'enclos du programme qui l'a démarré. Quand `cmd.exe` partait le premier, `wineserver` ne voyait pas `/bin/bonjour.exe`.

**La correction (choisie par Alex) :** quand le Portail lance un `.exe`, le noyau ajoute **ce seul fichier, en lecture**, à l'enclos du `wineserver` de l'utilisateur wine. Un `wineserver` qui démarre reçoit aussi les `.exe` des programmes Windows déjà lancés. `wineserver` est reconnu par son fichier (`/opt/wine/bin/wineserver`), pas par son nom, qu'un programme peut changer. Les programmes Windows gardent leur enclos serré ; c'est la seule exception à « un enclos ne s'élargit jamais ». L'enclos passe de 16 à 32 places (Wine en prend 11).

**Prouvé :** en forçant `cmd.exe` à démarrer `wineserver` en premier, **18 ratés sur 18** avant la correction, **0 sur 25** après.

### Bogue 2 : le pilote AHCI abandonnait une commande qui tournait encore

**Ce qu'on voyait :** des disques abîmés après la course. Des bitmaps fausses (des blocs pris marqués libres, 6 Mo marqués pris pour rien), et une fois `/root`, `/sys` et `/tmp` écrasés. C'était l'essai de **démarrage** « 6 Mo écrits par 64 Ko » qui ratait, sans Wine : seulement quand 4 à 6 QEMU tournaient en même temps sur l'ordinateur.

**La cause :** sous cette charge, la commande FLUSH (vider le cache du disque) de QEMU prenait plus de 5 secondes. Le pilote l'abandonnait au bout de 5 s **sans l'arrêter**, et lançait la commande suivante dans la même case. La carte travaillait sur les deux : des lectures et écritures ratées ou mêlées, et ext2 écrivait de mauvais blocs.

**La correction :**
1. Une commande a **30 secondes**, comme sous Linux. Un FLUSH peut aussi être long sur un vrai disque qui range son cache.
2. Si elle ne finit toujours pas, ou si le disque signale une erreur, **le port AHCI est arrêté et repart** (un COMRESET si le disque reste occupé). La commande est annulée, la carte n'écrit plus en mémoire derrière nous, et le journal dit « Disque : commande … le port AHCI est remis à zéro ».

**Prouvé :**
- 6 LexCore en même temps : les essais de disque et d'ext2 ratent **6 fois sur 6** avant, **0 sur 6** après.
- Contre-épreuve de la remise à zéro : avec un délai réduit exprès à 20 ms, **50 commandes annulées**, aucune panique, et les commandes suivantes marchent (LexCore finit de démarrer).

**Après les deux corrections :** la même grosse course, quatre LexCore pendant 15 minutes et que des tours Wine, donne **186 tours Wine, 0 raté**, la mémoire identique à chaque tour, e2fsck propre.

**Limites honnêtes :**
- `wineserver` voit les `.exe` de **tous** les programmes Windows lancés pendant sa vie, pas seulement celui qu'il sert à cet instant. Un programme Windows qui lancerait lui-même `/opt/wine/bin/wineserver` recevrait aussi ces chemins, en lecture.
- Un disque qui ne répond plus du tout fait encore remonter une erreur à ext2, qui ne se protège pas : sous Linux, ext2 repasserait en lecture seule. LexCore ne le fait pas encore (fait en v0.37).
- Un seul processeur, comme toujours : les courses entre processeurs ne sont pas éprouvées.

### v0.35 : le premier bogue trouvé par l'endurance, un processus tué mourait sur la pile d'un autre

**Ce qui s'est passé :** la première endurance sur GitHub a planté au 162e tour : `Exception 14 : Faute de page`, dans l'ordonnanceur. Chez moi, avec huit LexCore en parallèle et leur disque sur le système de fichiers Linux (rapide comme sur GitHub), 7 sur 8 plantaient en 15 minutes. Les plantages avaient l'air différents, dans l'ordonnanceur, dans `chaos` ou dans `utilisateurs`, avec chaque fois des données sans sens.

**L'enquête :**
1. Le message de panique donne maintenant les registres, CR3, le haut de la pile et la tâche. On y lisait chaque fois la même chose : `finir_thread` → `signal_envoyer_a(parent, SIGCHLD)`, puis un `ret` vers 0x82. 0x82, ce sont des drapeaux du processeur, lus à la place d'une adresse de retour : la pile était décalée.
2. Des pièges temporaires : un numéro magique dans chaque tâche, le tas rempli de `6B` à chaque libération, chaque pile remplie d'un motif pour mesurer sa profondeur. Aucune tâche abîmée dans la liste, aucune pile débordée (la plus profonde : 3,7 Ko sur 16). Mais une tâche **sauvait son contexte hors de sa propre pile**.

**La cause :** à la fin d'une interruption, le noyau peut changer de tâche, puis livre ses signaux à la nouvelle tâche. Il tournait encore sur la pile de l'**ancienne** : le changement de pile ne se faisait qu'au tout dernier moment, dans `isr.S`. Avec un signal mortel (SIGKILL), la nouvelle tâche mourait là. Depuis la v0.33, mourir peut s'endormir : fermer ses fichiers attend le verrou du disque. La mourante sauvait donc son contexte sur la pile d'une autre, qui l'écrasait en repartant. Avant la v0.33, mourir ne s'endormait jamais, et ce mauvais chemin ne faisait pas de dégât.

**La correction :** `isr.S` passe d'abord sur la pile de la tâche à reprendre, puis lui livre ses signaux. Et un nouveau blindage : l'ordonnanceur refuse une tâche dont le contexte est hors de sa pile, et s'arrête tout de suite avec son nom plutôt que de planter plus tard n'importe où.

**Prouvé :**
- **Sans la correction** (contre-épreuve) : le nouveau blindage arrête LexCore dans 4 instances sur 4, « la tâche se sauve hors de sa pile » (dans `threads`, `chaos` et `utilisateurs`).
- **Avec la correction** : 8 LexCore pendant 20 minutes chacun, 2 623 tours en tout, aucun plantage, aucun raté, la mémoire identique à chaque tour, e2fsck propre.

**Le deuxième bogue trouvé n'était pas dans le noyau :** une instance restait bloquée dans `/bin/signaux`. L'essai attendait son signal avec `while (!recu) pause();`. Si le signal arrive entre le test et `pause()`, il est déjà traité, et `pause()` attend pour toujours. Linux ferait pareil : c'est la course classique. L'essai utilise maintenant `sigsuspend`, et la même course est corrigée dans `/bin/minuteries`.

**Sur GitHub ensuite :** 30 minutes, 1 195 tours, **aucun plantage**, la mémoire identique (avant : planté au 162e tour). Mais 7 tours ont raté au même essai de temps de `/bin/minuteries` : un `nanosleep` de 25 ms réveillé après plus de 80 ms. Là-bas, le disque est rapide, donc les trois `/bin/endurance` calculent sans arrêt. `/bin/minuteries` roule maintenant seul après eux, comme `/bin/fichiers`. Une 3e course est sortie dans `/bin/attente` : il partait son chronomètre après `fork`, et un parent mis en attente juste après mesurait moins que les 80 ms de l'enfant. Le chronomètre part maintenant avant.

**Limites honnêtes :**
- Il n'y a pas encore d'essai court et sûr qui reproduise ce bogue dans `make test`. Il faut de la charge et du temps : c'est l'endurance de chaque nuit qui le garde.
- **L'ordonnanceur est un simple tourniquet :** une tâche qui se réveille (fin d'un `sleep`, d'une attente) passe après toutes les tâches prêtes, 10 ms chacune. Sous forte charge, son retard grandit avec le nombre de tâches. Linux favorise les tâches qui se réveillent ; LexCore le fait seulement pour le disque (v0.33). À améliorer plus tard (fait en v0.38).

### v0.34 : essais d'endurance, LexCore tourne longtemps et sa mémoire ne bouge pas d'un octet

**La question :** les essais ordinaires lancent chaque programme une fois. Une fuite de 48 octets par processus, ou un oubli qui arrive une fois sur cent, passerait inaperçue. Un vrai système tourne des jours.

**L'essai :** `make test-endurance MINUTES=20` démarre LexCore avec l'option `endurance=20`. Il roule tour après tour, pendant le temps demandé :
- **Trois `/bin/endurance` en même temps** (nouveau programme Linux, gcc + glibc). Chacun mélange, dans son propre dossier `/tmp/endurance-<pid>` :
  - 24 fichiers de tailles au hasard, écrits en morceaux pas alignés, relus octet par octet, puis allongés, coupés, réécrits au milieu, renommés et supprimés ;
  - 8 enfants (`fork`, `waitpid`, le bon code) et un `execve` de `/bin/true` ;
  - 1 Mo par un tube ;
  - 4 threads avec mutex et `malloc` ;
  - `mmap` anonyme de 2 à 7 Mo, et `MAP_SHARED` sur un fichier avec `msync` ;
  - 200 allers-retours par une paire de sockets.
- **En même temps, un des 21 essais Linux ordinaires**, chacun son tour (fork, tubes, signaux, limites, enclos, Portail, course...). `/bin/fichiers` roule seul après les trois : il compare l'espace libre de tout le disque avant et après, ce que les autres feraient bouger. `/bin/minuteries` aussi (depuis la v0.35) : il mesure des délais de réveil.
- **Un tour sur dix, le chaos** : des milliers d'appels système au hasard.

**Après chaque tour, le noyau mesure sa mémoire.** Elle doit être exactement celle d'après le 2e tour : le tas à l'octet près, et les pages libres (en comptant celles que le tas a prises pour grandir). À la fin, e2fsck vérifie le disque.

**Mesuré** (10 minutes, QEMU) : **85 tours**, 255 `/bin/endurance` et 8 chaos, **aucun raté**, la mémoire **identique à chaque tour**, le disque propre.

**Contre-épreuves :**
- une fuite injectée dans le noyau, 48 octets une fin de thread sur 500 : vue à l'octet près (le tas passe de 16 888 480 à 16 888 528), l'essai échoue ;
- `ftruncate` qui « oublie » son travail une fois sur 37 : `/bin/endurance` le voit en relisant, l'essai échoue.

**Une erreur trouvée :** au premier essai, `/bin/fichiers` a échoué au 23e tour. Ce n'était pas le noyau : il compte l'espace libre de tout le disque, et les trois `/bin/endurance` écrivaient pendant ce temps. Il roule maintenant seul.

**Sur GitHub :** l'endurance roule **chaque nuit**, 30 minutes (`.github/workflows/endurance.yml`), et à la demande avec la durée voulue. Elle ne ralentit pas les envois ordinaires.

**Limites honnêtes :**
- **Wine n'y est pas encore** : un seul `cmd.exe` prend quelques minutes sous QEMU. Ce sera la 2e partie (fait en v0.36).
- **Un seul processeur** (QEMU sans KVM) : les courses entre processeurs ne sont pas éprouvées, LexCore n'en utilise qu'un.
- **Un « tour juste » ne prouve pas qu'il n'y a aucun bogue rare** : seulement qu'il n'est pas sorti pendant ces tours.

### v0.33 : le disque prévient par interruption, les autres tournent pendant qu'il travaille

**Avant :** quand un programme lisait le disque, le processeur tournait en rond en attendant la fin de chaque commande AHCI, interruptions coupées. Personne d'autre ne pouvait travailler pendant ce temps.

**Maintenant :** la carte AHCI envoie une interruption quand une commande est finie. La tâche qui attend s'endort, les autres tournent, et l'interruption la réveille. Elle passe alors devant les autres, pour ne pas attendre le prochain tic d'horloge (10 ms).

Ce changement en ouvre d'autres : un appel système peut maintenant s'endormir au milieu d'ext2. Quatre protections :
1. **Le verrou du disque :** ext2 (cache, blocs retenus, superbloc, cartes de bits), les tampons du pilote et les objets partagés de `mmap` passent une tâche à la fois. Les autres attendent leur tour en dormant. Une même tâche peut le reprendre (ext2 s'appelle lui-même).
2. **Les objets tenus :** chaque fichier ouvert qu'un appel utilise est gardé en vie jusqu'à la fin de l'appel, même si un autre thread fait `close` (comme Linux). Ça bouche aussi un trou plus ancien : un `read` bloqué sur un tube pendant qu'un autre thread fermait le descripteur.
3. **Les copies sûres :** ext2 copie vers et depuis les programmes avec `copie_sure`. Si un autre thread a fait `munmap` pendant l'attente, l'appel rend une erreur au lieu de planter le noyau.
4. **Un processus qui se termine** ferme ses fichiers avant d'être marqué terminé : il peut encore attendre le disque. Sans ça, il ne pourrait pas attendre son tour au verrou.

Et un filet de sécurité : **la quarantaine**. Un objet fermé n'est pas rendu au tas tout de suite : il est marqué mort, avec une position piégée, et il attend parmi les 32 derniers fermés. S'il est modifié après sa fermeture, le noyau le compte, et un essai vérifie que ça reste à 0.

**Mesuré** (QEMU, AHCI) :

| | En boucle (`ahci=boucle`) | Avec l'interruption |
|---|---|---|
| Disque brut (noyau) | ~85 Mo/s | ~80 Mo/s |
| ext2 lecture du disque (noyau) | ~46 Mo/s | ~44 Mo/s |
| Une autre tâche pendant une lecture de 4 Mo | compteur à **0** | compteur **+12 millions** |

Nouveaux essais :
- **Dans le noyau :** une tâche « compteur » tourne pendant une lecture de 4 Mo, faite d'un seul appel, interruptions coupées. Deux tâches écrivent, relisent (cache vidé) et effacent dans ext2 en même temps : elles se croisent environ 200 fois au verrou, et tout est juste et rendu.
- **`/bin/course`, un vrai programme :**
  - `close` pendant un gros `read` : 4 sur 4 arrivent pendant la lecture, et les octets lus sont justes ;
  - `close` pendant un `read` bloqué sur un tube : le `read` reçoit les données ;
  - `munmap` du tampon pendant un `read` : 4 lectures sur 4 sont coupées, sans plantage ;
  - 3 processus écrivent, relisent et effacent leurs fichiers en même temps.

Les contre-épreuves faites :
- **sans verrou :** 9 essais tombent et e2fsck trouve le disque abîmé ;
- **sans objets tenus :** l'essai du tube tombe ;
- **sans copie sûre :** PANIQUE du noyau ;
- **une écriture exprès dans un objet fermé :** la quarantaine la voit.

`ahci=boucle` sur la ligne du noyau garde l'ancienne attente en boucle.

**Une erreur trouvée en route :** la tâche du noyau porte le numéro 0, qui voulait aussi dire « personne n'attend ». Le réveil rapide ne la trouvait jamais, et le disque tombait à 3 Mo/s pour elle seule. Corrigé (le numéro est rangé + 1).

**Une deuxième erreur, de la v0.30 :** l'essai « la carte AHCI est utilisée » regardait si le nom du pilote commençait par un A. Or « ATA, PIO » commence aussi par un A : l'essai aurait passé même sur le vieux pilote. Il demande maintenant au pilote s'il fait du DMA. Le pilote PIO l'a montré en faisant tomber les nouveaux essais AHCI.

Limites honnêtes :
- **Un seul verrou pour tout le disque**, comme le « grand verrou » des débuts de Linux. Deux programmes qui lisent deux fichiers différents passent quand même l'un après l'autre. Ce qui change, c'est que le processeur sert aux autres pendant ce temps.
- **Une commande à la fois** (case 0 sur 32 ; NCQ pas utilisé).
- **L'interruption est partagée à l'ancienne** (ligne PCI par le PIC, pas de MSI ni d'APIC). Si un autre pilote a déjà pris la ligne, on revient à l'attente en boucle.
- Le PIO (le pilote de secours) attend toujours en boucle.
- La quarantaine attrape une écriture dans un objet fermé, pas une simple lecture.

### v0.32 : l'horloge ne perd plus de temps

**Le défaut :** l'horloge comptait un tic par interruption du minuteur (100 par seconde). Quand le noyau gardait les interruptions coupées longtemps (un gros appel système, le disque), les tics de ce temps-là étaient perdus : un seul était compté à la fin. L'heure des programmes prenait du retard, et leurs mesures de vitesse mentaient (voir v0.31).

**La correction :** au démarrage, le noyau étalonne le compteur du processeur (TSC) sur 50 tics du minuteur. Le TSC avance toujours, même interruptions coupées. À chaque interruption, le noyau compte autant de tics que le temps vraiment écoulé : si 1 seconde a passé, les 100 tics sont rattrapés d'un coup, un à la fois, pour que le temps processeur, `alarm` et `setitimer` voient chacun passer. L'heure fine (`clock_gettime`) se lit aussi dans le TSC, jamais en arrière. Sans TSC (très vieux processeurs), l'ancienne façon reste.

**L'essai, avec un témoin indépendant :** l'horloge CMOS du PC change de seconde toute seule. Le noyau coupe les interruptions pendant 2 secondes CMOS, puis compte les tics : 202 sur 200 attendus (l'essai accepte 190 à 215). Contre-épreuve : avec un seul tic par interruption (l'ancienne façon), il en compte 1, et l'essai tombe.

**`/bin/vitesse` retrouve ses vitesses**, et elles concordent maintenant avec la mesure du noyau. Sur AHCI : environ 4 300 Ko/s en écriture avec fsync et 40 000 Ko/s en lecture du disque, contre environ 4 650 et 44 000 Ko/s mesurés par le noyau. Avec l'ancienne horloge, le même programme affichait 5 979 Ko/s en écriture : trop haut.

Limites honnêtes :
- Le TSC est étalonné une fois au démarrage, sur 500 ms : précis à environ 1 %. Un processeur qui change de fréquence en marche (vrais PC sans « TSC invariant ») ferait dériver l'horloge ; QEMU n'a pas ce problème. À revoir pour le vrai PC (étape 4b).
- L'heure réelle vient toujours de l'horloge CMOS lue une fois au démarrage : pas de réseau, donc pas de mise à l'heure.
- Un seul processeur.

### v0.31 : ext2 accéléré (13 fois plus vite sur AHCI)

Avec AHCI, une commande au disque coûte presque le même temps qu'elle porte 4 Ko ou 64 Ko. ext2 en envoyait beaucoup trop, et des petites :
- **en lecture**, un bloc de 4 Ko par commande ;
- **en écriture**, 3 commandes par bloc neuf, et même 4 dans un gros fichier : la carte des blocs libres, le bloc rempli de zéros pour rien, la table d'indirection, puis les données.

Les corrections :
1. **Lecture en avance** : quand un bloc manque dans le cache, les 16 blocs suivants viennent avec lui, en une seule commande de 64 Ko. Seulement en DMA : en PIO, chaque octet de plus coûte du temps au processeur.
2. **Écritures groupées** : les blocs pleins qui se suivent sur le disque partent en une seule commande.
3. **Pas de zéros inutiles** : un bloc de données neuf n'est plus mis à zéro sur le disque. S'il n'est écrit qu'en partie, le reste est complété par des zéros **en mémoire** : jamais de vieux restes d'un fichier effacé.
4. **Blocs retenus** : les cartes (blocs et inodes) et les tables d'indirection changées pendant une opération restent en mémoire, et partent sur le disque une seule fois à la fin, avec le superbloc et les groupes. Rien ne reste retenu d'une opération à l'autre ; un bloc écrit ou libéré par un autre chemin fait oublier sa copie retenue.

**Mesuré par le noyau** (compteur du processeur ; 6 Mo écrits par 64 Ko, cache vidé, relus et comparés) :

| ext2 | Avant (v0.30) | Après |
|---|---|---|
| AHCI, écriture | 364 Ko/s | **4 759 Ko/s** (13 fois) |
| AHCI, lecture du disque | 3 477 Ko/s | **45 511 Ko/s** (13 fois) |
| PIO, écriture | 181 Ko/s | 597 Ko/s (3 fois) |
| PIO, lecture | 1 656 Ko/s | 1 689 Ko/s (pareil, voulu) |

Les essais du disque passent de 41 à 4 secondes sur AHCI.

Nouveaux essais : le fichier de 6 Mo touche les blocs directs, les tables simples et les tables doubles. Des morceaux « de travers » (pas alignés sur les blocs) : un bloc neuf à moitié écrit doit montrer des zéros, et un fichier agrandi par `truncate` aussi. Effacer les 6 Mo rend tous les blocs. Contre-épreuves faites, chacune fait tomber les essais :
- pas de zéros dans un bloc neuf : le vieux contenu d'un fichier effacé réapparaît ;
- blocs retenus jamais écrits : 9 essais tombent et e2fsck trouve le disque abîmé ;
- lecture en avance mal rangée : 17 essais tombent.

**Une erreur corrigée : les vitesses de `/bin/vitesse` étaient fausses** (v0.29 et v0.30 : « environ 6,5 Mo/s »). L'horloge de LexCore perd des tops pendant que le noyau travaille les interruptions coupées (lire le disque, par exemple), donc un programme croit que le temps passe moins vite qu'en vrai. Le vrai ext2 d'avant écrivait à 364 Ko/s, pas à 6 Mo/s. `/bin/vitesse` ne montre plus de vitesse : il vérifie seulement les données. La mesure fiable est celle du noyau, au démarrage.

Limites honnêtes :
- **L'horloge perdait des tops** quand les interruptions étaient coupées longtemps (voir plus haut) : réparé en v0.32.
- Les écritures restent « write-through » : chaque opération écrit ses données tout de suite (pas de cache d'écriture différée comme Linux). Plus sûr à une coupure de courant, mais plus lent.
- Si une écriture groupée échoue (erreur du disque), les blocs déjà pris restent au fichier avec leur ancien contenu, au-delà de sa taille.

### v0.30 : le disque des PC modernes (PCI et AHCI)

**PCI : trouver les cartes de l'ordinateur.** `src/pci.c` parcourt le bus PCI (les ports 0xCF8/0xCFC, le « mécanisme 1 » de la norme) et note chaque carte : vendeur, modèle, classe (01 = stockage, 03 = écran, 06 = pont...) et ses adresses (BAR). La commande `pci` du shell les liste. Sous QEMU : 7 appareils, dont la carte AHCI. Essais : le pont hôte se trouve et sa configuration se relit, une carte de stockage existe, un 2e parcours trouve exactement la même chose.

**AHCI : le disque SATA, en DMA.** `src/ahci.c`, écrit d'après la norme publique « Serial ATA AHCI 1.3.1 ». Au lieu que le processeur fasse passer chaque mot de 2 octets (PIO), le noyau prépare une commande (quoi lire, où le mettre) et **la carte copie elle-même** jusqu'à 64 Ko d'un coup en mémoire (DMA, « bus master »). Les registres de la carte, à une adresse physique haute (vers 0xFEB00000), sont associés dans une nouvelle zone du noyau, sans cache (0xF4000000). C'est le même pilote qui servira sur un vrai PC (étape 4b).

- `make test` et `make test-wine` tournent maintenant sur un disque **AHCI** (tout passe, Wine compris).
- **L'ancien pilote PIO reste en secours** : s'il n'y a pas de carte AHCI, ou avec `disque=pio` sur la ligne de commande du noyau. `make test-pio` (lancé à la fin de `make test`) le vérifie : disque en IDE, essais du disque, `/bin/vitesse`, e2fsck.
- Nouveaux essais : un disque doit répondre (avant, un disque absent sautait les essais sans le dire) ; avec une carte AHCI, c'est bien elle qui sert.
- Contre-épreuves : AHCI qui écrit sans copier les données, puis AHCI qui ne démarre pas : les essais tombent.

**La vitesse, mesurée honnêtement** (QEMU sans accélération, compteur du processeur étalonné sur l'horloge) :

| | Disque brut (64 Ko à la fois) | Par ext2 (`/bin/vitesse`) |
|---|---|---|
| AHCI, DMA | **91 Mo/s** | 6,4 Mo/s (faux : voir v0.31, le vrai était 0,36 Mo/s en écriture) |
| ATA, PIO | 1,9 Mo/s | ~6,5 Mo/s (faux, voir plus bas) |

Le pilote AHCI est **presque 50 fois** plus rapide. Mais ext2 lit et écrit un bloc de 4 Ko à la fois : c'est maintenant lui le frein, et le prochain travail (lire plusieurs blocs d'un coup, lecture en avance).

Limites honnêtes :
- Le pilote attend la fin de chaque commande en regardant le registre (pas encore d'interruption du disque) ; il coupe les interruptions pendant ce temps, comme le pilote PIO.
- Les données passent par 16 pages tampons (64 Ko) puis sont copiées : simple et sûr, une copie de plus.
- Les mesures du PIO faites dans les programmes (`/bin/vitesse`) sont trop belles : le PIO coupe les interruptions longtemps et l'horloge perd des tops. La mesure du disque brut, faite par le noyau avec le compteur du processeur, est la bonne.
- Un seul disque SATA, le premier trouvé ; adresses sur 32 bits (2 To au plus).

### v0.29 : blindage, l'enclos 3e partie (/proc ne montre plus les autres)

**Le trou :** dans l'enclos de Wine, `/proc` est en lecture (Wine y lit `/proc/self/exe`). Un `.exe` pouvait donc demander `readlink /proc/<pid>/exe` ou `/proc/<pid>/cwd` pour **n'importe quel** pid, et apprendre le programme et le dossier des processus de root et des autres.

**La correction, même idée que `hidepid=2` dans Linux :** un processus enfermé dans un enclos ne voit dans `/proc` que :
- lui-même (`/proc/self`, `/proc/<son pid>`) ;
- les processus **du même utilisateur** enfermés dans un enclos **identique ou plus petit** (Wine voit encore `wineserver` et ses propres enfants).

Les autres pids n'existent pas : `ENOENT`. Sans enclos (root, le shell), rien ne change. « Plus petit » se vérifie entrée par entrée : tout ce que l'autre enclos laisse voir, le mien le laisse déjà voir, avec les mêmes droits ou moins (`enclos_contient`). Un processus du même utilisateur **sans** enclos est donc invisible : il voit plus que moi.

Vérifié dans `/bin/enclos` : root, un processus de wine sans enclos et un autre dans un enclos **différent** (il voit `/etc`) sont invisibles depuis l'enclos ; `/proc/1/cmdline` donne `ENOENT` ; `/proc/self/exe` marche ; un enfant dans le même enclos, et un autre dans un enclos plus petit, se voient ; `/proc/meminfo` reste lisible ; root sans enclos voit tout, comme avant. Contre-épreuve faite (filtre coupé : l'essai tombe). Chaque voisin dit qu'il est prêt par un tube avant les essais : pas de course (une première version de l'essai en avait une, attrapée par la contre-épreuve). Le test Wine complet passe encore (bonjour.exe, `cmd /c set /a 6*7`).

Ce que `/proc` montre d'autre, vérifié : LexCore n'a ni liste de `/proc`, ni `cmdline`, ni `environ` ; `/proc/meminfo` et `/proc/stat` ne parlent que du système entier (mémoire, temps processeur, nombre de processus), comme sous Linux.

**Aussi dans cette version, pour préparer AHCI :** `/proc/sys/vm/drop_caches` (root, comme Linux : vider le cache des blocs) et `/bin/vitesse`, qui écrit 4 Mo, vide le cache, relit et vérifie chaque octet. Mesure de départ, pilote PIO sous QEMU sans accélération : environ 6,5 Mo/s en écriture et en lecture, 110 Mo/s depuis le cache.

Limites honnêtes : `kill(pid, 0)` dit encore si un pid existe (`EPERM` au lieu de `ESRCH`), comme avec `hidepid` dans Linux, qui ne le cache pas non plus. Il ne donne ni le nom ni le programme. Le test Wine n'a pas d'essai à lui pour `/proc` : Wine ne peut pas lancer un programme Linux d'essai dans son enclos ; les essais sont dans `/bin/enclos`, avec le même genre d'enclos.

### v0.28 : blindage, l'essai chaos et l'enclos 2e partie

**L'essai chaos : des milliers d'appels système au hasard, et le noyau doit tenir.** `/bin/chaos` lance 60 lots de 100 appels (6 000 en tout) tirés au hasard parmi les 460 numéros de Linux, plus l'appel 1000 de l'enclos. Chaque lot tourne dans un enfant qui a tout perdu : utilisateur `wine`, enclos réduit à `/tmp/chaos`, 32 Mo de mémoire, 2 secondes de processeur, 64 fichiers. Les arguments sont piégés : pointeurs vers le noyau, adresses tout près de zéro, à cheval sur une page, chemins de 700 caractères, nombres géants, numéros de fichiers au hasard. `sigreturn` et `set_thread_area` sont dans le tirage (une pile ou une table piégée, en plein cœur du noyau).

- Un enfant a le droit de mourir (il s'est peut-être démappé son propre code) ; **le noyau, lui, doit survivre**.
- Après : **toute la mémoire est rendue**, à la page et à l'octet près (vérifié par le noyau) ; `/etc/passwd` n'a pas bougé ; aucun enfant oublié ; `/tmp/chaos` se vide ; e2fsck trouve le disque propre.
- Un lot qui bloque (lire un tube vide...) est tué après 1,5 s. Le journal des appels inconnus se tait le temps de l'essai.
- **Même graine = même chaos** : `chaos <graine> <lots>` refait exactement le même tirage, pour reproduire un plantage ou rouler plus longtemps à la main.

Résultat : 6 000 appels au hasard, **aucune PANIQUE**. Environ la moitié des lots se terminent normalement, l'autre moitié sont arrêtés par un signal (ils se coupent la branche), quelques-uns bloquent et sont tués.

**L'enclos, 2e partie : trois trous bouchés** (trouvés à la relecture), chacun avec son essai et sa contre-épreuve :

1. **Les fichiers ouverts avant l'enclos.** Au `execve` dans un enclos, les fichiers que l'enclos ne laisse pas voir sont fermés : le nouveau programme reçoit `EBADF`. Les tubes et les prises restent (Wine passe sa prise à `wineserver`). Quand le Portail fait entrer un programme dans le monde Windows, tout est fermé sauf 0, 1 et 2. Avant le `execve`, un fichier déjà ouvert reste lisible, comme avec Landlock (écrit dans `enclos.h`).
2. **Un `.exe` au chemin trop long** (plus de 127 caractères) : refusé avec `ENAMETOOLONG`, au lieu d'être coupé en silence. Wine ne démarre jamais si son enclos ne se construit pas au complet.
3. **`/dev` et `/proc`** (fabriqués par le noyau, pas sur le disque) passent maintenant par l'enclos : hors de la liste, ils n'existent pas. Exception voulue : écrire dans `/dev/null` (et lire `/dev/zero`, `/dev/urandom`) marche même si `/dev` est en lecture seule. Wine reçoit `/proc` en lecture : il y lit `/proc/self/exe` pour trouver ses bibliothèques.

Limites honnêtes : le chaos de `make test` reste court (6 000 appels, sous QEMU sans accélération) ; il tire les numéros au hasard, sans connaître la forme de chaque appel (un « fuzzer » plus fin, comme syzkaller pour Linux, trouverait plus). `fork`, `clone`, `exit` et les attentes sans fin sont écartés du tirage. (Dans l'enclos de Wine, `/proc` montrait encore le programme des autres processus : bouché en v0.29.)

### v0.27 : blindage, l'enclos (Wine ne voit plus tout le disque)

**Wine et ses `.exe` vivent maintenant dans un enclos.** Avant, Wine voyait tout le disque par `Z:\` (lisible par tous). Maintenant, le noyau lui donne une **liste de dossiers permis**. Hors de la liste, un fichier **n'existe pas** (`ENOENT`). C'est la même idée que Landlock dans Linux.

| Dans l'enclos de Wine | Droit |
|---|---|
| `/home/wine`, `/tmp`, `/dev/shm` | lecture et écriture |
| `/opt/wine`, `/lib`, `/lib32`, `/etc`, `/dev`, `/sys` | lecture seule (écrire, effacer, `chmod` : `EACCES`) |
| le `.exe` lancé lui-même | lecture seule (pas le reste de son dossier) |
| tout le reste (`/root`, `/bin`, `/bienvenue.txt`...) | n'existe pas |

- **Le noyau juge le vrai chemin**, une fois les liens symboliques suivis et les `.` et `..` enlevés. Un lien vers `/` (le `Z:` de Wine), un lien relatif ou des `..` ne font pas sortir de l'enclos.
- **Les dossiers de passage** (`/`, `/home`...) se laissent traverser et lister, mais n'y montrent que le chemin vers l'enclos. On n'y crée rien.
- **L'enclos ne s'enlève jamais et ne s'élargit jamais** : il passe aux enfants (`fork`) et reste après `execve`.
- **Le Portail** y fait entrer Wine quand root lance un `.exe` (avec l'utilisateur `wine` de la v0.26).
- **Un appel propre à LexCore** (numéro 1000) permet à un programme d'entrer lui-même dans un enclos : lignes `r /chemin` (lecture) ou `w /chemin` (lecture et écriture).

**Nouvel essai `/bin/enclos`** (25 vérifications) : un enfant entre dans un enclos et essaie toutes les portes vers un secret (chemin direct, lien absolu, lien relatif, lien vers `/`, `..`, `rename` vers le dehors, lister `/`, s'élargir, `fork`, `execve`). **`make test-wine`** demande à `cmd.exe` si `Z:\bienvenue.txt` existe : il doit être caché. **Contre-épreuve** : quand le jugement de l'enclos est coupé dans le noyau, les deux essais tombent en échec.

L'enclos a aussi fait trouver un piège en route : les marques de l'enclos d'un fichier tout juste créé n'étaient pas initialisées. Le vieil essai de mémoire partagée l'a attrapé ; c'est corrigé, avec un essai de plus (`lseek` puis `fchmod` dans l'enclos).

Limites honnêtes : l'enclos ne s'applique que par le Portail (root qui lance un `.exe`) ou par l'appel 1000 ; lancer `/opt/wine/bin/wine` à la main en root ne l'enferme pas. Le « portail natif » de LexCore (sans Wine) n'est pas encore enfermé. `/proc` reste visible (il est fabriqué par le noyau, pas sur le disque). Les chemins de plus de 127 caractères ne peuvent pas être une entrée de la liste. L'appel 1000 n'existe que dans LexCore (Linux a Landlock, avec trois appels plus complexes).

### v0.26 : blindage, de vrais utilisateurs et Wine ne tourne plus en root

**Chaque processus a maintenant une identité, comme sous Linux.** Il y a deux utilisateurs : `root` (0), le système, et `wine` (1000), le monde Windows. Avant, tout tournait en root et les permissions des fichiers étaient gardées sans être respectées. Maintenant, LexCore les fait respecter.

- **Les trois identités** : réelle, effective et sauvée (`setuid`, `setgid`, `setreuid`, `setresuid`, `setgroups`, `getresuid`... en 16 et 32 bits). C'est l'identité **effective** qui décide des droits. Un utilisateur ordinaire ne peut reprendre qu'un de ses trois uid, donc il ne redevient jamais root.
- **Les droits des fichiers** (propriétaire, groupe, autres) sont vérifiés à `open` (lire, écrire, `O_TRUNC`), `truncate`, `chdir`, `execve` et `access`. `access` utilise l'identité **réelle**, comme Linux. Pour atteindre un fichier, il faut aussi le droit **x sur chaque dossier du chemin** : wine ne peut pas entrer dans `/root` (700).
- **Root passe outre** la lecture et l'écriture, mais il lui faut au moins un bit x pour lancer un programme Linux.
- **Créer, effacer ou renommer** demande d'écrire dans le dossier. Dans un dossier « collant » comme `/tmp` (1777), on n'efface et on ne renomme que ses propres fichiers. Un fichier créé appartient à celui qui le crée.
- **`chmod`** est réservé au propriétaire ou à root. **`chown`** est réservé à root ; le propriétaire peut seulement changer le groupe vers un de ses groupes.
- **Les signaux** : on ne peut signaler (`kill`, `tkill`, `tgkill`) que ses propres processus, sauf root. Un `.exe` ne peut donc pas tuer `wineserver` ni le shell de root. `prlimit` sur un autre processus suit la même règle, et seul root peut monter une limite dure.
- **`stat`** et **`SO_PEERCRED`** rendent maintenant le vrai propriétaire et le vrai uid.
- **Le Portail** : quand root lance un `.exe`, Wine démarre sous l'utilisateur `wine`, chez lui (`HOME=/home/wine`, `/home/wine/.wine`), jamais en root. Un `.exe` n'a pas besoin du bit x, comme `wine fichier.exe` sous Linux (Wine installe les siens en 644) : il suffit de pouvoir le lire.
- **Le disque** : `outils/disque.sh` construit l'image avec les vrais propriétaires (root partout, wine pour `/home/wine`) grâce à `fakeroot`, sans `sudo`. Les modes sont normalisés : 755 et 644, `/tmp` en 1777, `/root` en 700. `/etc/passwd` et `/etc/group` connaissent `wine`.

**Nouvel essai `/bin/utilisateurs`** : un enfant devient wine, puis essaie de lire, écrire, vider, effacer et renommer des fichiers de root, de traverser `/root`, de faire `chmod`/`chown`, d'envoyer un `SIGKILL` à root, et de redevenir root. Tout doit être refusé (`EACCES` ou `EPERM`), et ses propres fichiers doivent rester à lui. **Contre-épreuve** : quand la vérification des droits est coupée dans le noyau, l'essai tombe en échec. **`make test-wine`** vérifie maintenant que `wineserver` a tourné sous l'uid 1000 (`/tmp/.wine-1000`, et pas de `/tmp/.wine-0`).

Cet essai a aussi trouvé un vieux bogue : `kill(-1)` envoyait le signal à l'appelant lui-même. Sous Linux, il l'épargne ; c'est corrigé.

Limites honnêtes : les bits setuid et setgid des fichiers sont gardés mais **pas appliqués** (lancer un programme setuid ne change pas d'identité). Il n'y a pas d'identité « système de fichiers » à part (`setfsuid` rend l'effective). Les ACL et les « capabilities » de Linux n'existent pas : root a tout ou rien. Wine voit encore tout le disque en lecture par `Z:\` (corrigé en v0.27 par l'enclos).

### v0.25 : blindage, les limites par processus

**Un programme qui s'emballe ne peut plus prendre toute la machine.** `setrlimit`, `getrlimit` et `prlimit64` existent pour de vrai : chaque processus a ses limites (avant, `getrlimit` rendait des valeurs fixes et `setrlimit` n'existait pas). Comme sous Linux, elles sont héritées au `fork` et gardées par `execve`, et la limite douce ne peut jamais dépasser la dure.

| Limite | Ce que LexCore fait respecter |
|---|---|
| `RLIMIT_NOFILE` (fichiers ouverts) | `EMFILE` au-delà ; `dup2` et `F_DUPFD` au-delà sont refusés |
| `RLIMIT_AS` (espace d'adresses) | `mmap` et `brk` rendent `ENOMEM` (le compte des pages ne se fait que si une limite est posée : rien ne ralentit par défaut) |
| `RLIMIT_DATA` (tas) | `brk` refuse de grandir |
| `RLIMIT_CPU` (secondes de processeur) | `SIGXCPU` à la limite douce, puis chaque seconde ; `SIGKILL` à la dure |

**Nouvel essai `/bin/limites`** (10 vérifications) : chaque limite est posée dans un enfant, puis dépassée. BusyBox (`ulimit -n`) confirme qu'elle passe par `execve`.

Limites honnêtes : `RLIMIT_DATA` ne compte que le tas (`brk`), alors que Linux compte aussi la mémoire privée de `mmap` ; seul root peut remonter une limite dure (depuis la v0.26) ; `RLIMIT_NPROC` et `RLIMIT_FSIZE` sont gardées et rendues, mais pas encore appliquées.

### v0.24 : blindage, les fichiers orphelins libérés au démarrage

**Couper la machine ne laisse plus de place perdue sur le disque.** Un fichier effacé pendant qu'il est encore ouvert (`wineserver` le fait pour ses fichiers temporaires) garde son inode et ses blocs jusqu'à sa dernière fermeture. Si la machine est coupée avant, cette fermeture n'arrive jamais : le fichier n'a plus de nom, mais sa place reste prise, et e2fsck s'en plaint (« Deleted inode has zero dtime »).

- **Au montage**, LexCore parcourt les inodes marqués pris dans les cartes d'ext2 (quelques milliers, pas les 131 072) et libère ceux qui n'ont plus aucun lien : leurs blocs, leur inode, et les compteurs des groupes. À ce moment-là, personne n'a rien d'ouvert. C'est ce que fait Linux.
- **Essai à chaque `make test`** : `outils/orphelins.sh` fabrique avec `debugfs` (l'outil officiel d'ext2) trois orphelins : un fichier de 14 Ko, un lien symbolique et un dossier. e2fsck les voit avant le démarrage, LexCore annonce « 3 fichier(s) orphelin(s) d'un arrêt brusque libérés », et e2fsck trouve le disque propre à la fin.

### v0.23 : blindage, la copie qui rend `EFAULT`

**Le noyau ne plante plus si un programme retire sa mémoire pendant un appel qui dort.** Un appel comme la lecture d'un tube, `poll` ou `waitpid` vérifie le tampon du programme, s'endort, puis écrit dedans au réveil. Entre les deux, un autre thread peut l'avoir retiré avec `munmap` (le piège « vérifié, puis utilisé »). Avant, c'était la panique du noyau.

- **`copie_sure`** (`src/copie.S`), comme `copy_to_user` de Linux : une seule instruction (`rep movsb`) touche la mémoire du programme. Si elle cause une faute de page sur une adresse de programme, le gestionnaire ne panique pas : il reprend la copie à sa sortie de secours, qui rend `EFAULT`.
- Elle sert dans les 10 chemins qui dorment : lecture et écriture des tubes (rien n'est perdu si la copie échoue), terminal, `eventfd`, `recvmsg`/`recvfrom` (morceaux, descripteurs reçus, en-tête), `waitpid`, `poll`, `select`, `epoll_wait`, et `WriteFile` du Portail.
- **Trois nouveaux essais** : un thread fait `munmap` pendant que l'autre dort dans `read`, `poll` ou `waitpid` ; chacun reçoit `EFAULT`. **Contre-épreuve** : avec la sortie de secours désactivée, ces essais font bien paniquer le noyau, donc ils prouvent quelque chose.

### v0.22 : blindage, 1re partie (le Portail strict)

**Un fichier piégé ne peut plus faire lire ou écrire le noyau hors de ses tampons.** Les deux chargeurs (ELF et PE) ont été relus, et chaque vérification de bornes s'écrit maintenant `a > taille - b` plutôt que `a + b > taille` : une valeur piégée comme `0xFFFFFFF0` ne peut plus faire « le tour » des 32 bits et passer le test. C'était possible avant pour les relocations d'un `.exe` (une écriture hors de l'image), ses importations, la table des segments d'un ELF et son `PT_INTERP`.

- **Le Portail vérifie l'en-tête PE avant d'envoyer un `.exe` à Wine** : un fichier qui commence par « MZ » sans en-tête PE 32 bits x86 complet est refusé (`ENOEXEC`) au lieu d'être confié à Wine.
- Un programme de plus de 64 Mo est refusé (`ENOMEM`), un dossier aussi (`EACCES`).
- **Nouvel essai `/bin/portail`** : 16 fichiers douteux (vide, tronqués, ELF 64 bits, `e_lfanew`, table des segments et `PT_INTERP` à `0xFFFFFFF0`, `.exe` 64 bits, en-tête optionnel trop court, 65 535 sections, importations, relocation vers `0xFFFFF000`, bloc de relocations de 4 Go…) sont tous refusés avec la bonne erreur, et le `.exe` intact roule toujours.

**Audit des pointeurs** : chaque appel système a été relu pour voir si un pointeur venant d'un programme est vérifié avant que le noyau s'en serve. Trois vrais trous ont été trouvés et fermés, chacun avec son essai :
- `clone` avec `CLONE_CHILD_SETTID` pouvait écrire 4 octets n'importe où dans le noyau ;
- `sendmsg` additionnait les tailles de 1024 morceaux sans surveiller le débordement : la somme faisait le tour, et le noyau copiait plus de 4 Go dans un tampon de 4 Ko ;
- une taille piégée dans les données de contrôle de `sendmsg` faisait tourner le noyau en rond, interruptions coupées (la machine gelait).

**`make test-wine`**, un essai lent à rouler avant chaque version : `bonjour.exe` tapé directement (le Portail → Wine) et `wine cmd /c echo`, puis l'absence de plantage et `e2fsck`. Le dossier de Wine (`wineboot`, 10 à 20 minutes sous QEMU) est préparé une seule fois et gardé tant que Wine ne change pas ; chaque essai roule ensuite sur un disque neuf, en environ 1 minute.

Reste connu à cette version : un appel qui dort pouvait encore faire planter le noyau si on lui retirait son tampon (réglé en v0.23).

### v0.21 : le Portail confie les `.exe` à Wine

**On tape `bonjour.exe` et c'est Wine qui le fait rouler.** Le Portail voit un `.exe` et lance à sa place `/opt/wine/bin/wine bonjour.exe ...`, comme `binfmt_misc` sous Linux. `cmd /c echo` marche aussi. Le chargeur PE de LexCore reste en secours : la commande `portail natif` du shell, ou `LEXCORE_PORTAIL=natif` dans l'environnement, lui renvoie les `.exe` (`portail wine` revient à Wine, le choix par défaut si Wine est installé). Le disque contient déjà `/root/.wine/user.reg` (pilote d'affichage vide), et les programmes reçoivent `HOME=/root`.

Pour que les programmes Windows se ferment proprement, LexCore a appris :
- **la vraie pile de signal secondaire** (`sigaltstack` + `SA_ONSTACK`, `SS_AUTODISARM`) : Wine y fait tourner ses gestionnaires et retrouve son TEB par l'adresse de la pile. Sans elle, `services.exe` et `winedevice.exe` plantaient à la fermeture avec `%fs` et `%gs` à zéro ;
- **des signaux par thread** : `tkill`/`tgkill` et les fautes (SIGSEGV, SIGPIPE) vont au thread visé, `kill` au processus entier, comme Linux. `wineserver` s'en sert pour suspendre ou arrêter un seul thread ;
- **`sigreturn` remet `%fs` et `%gs`** tels qu'ils ont été sauvés (Wine garde son TEB dans `%fs`, glibc son TLS dans `%gs`) ;
- **`/proc/self/exe`** montre le programme vraiment chargé (`wine` pour un `.exe`) : Wine y retrouve ses bibliothèques ;
- `memcpy`, `memset`, `memmove`, `memcmp` pour le noyau lui-même, 256 fichiers mappés notés par processus, `removexattr` (pas d'attributs étendus).

Le message d'un programme arrêté par une faute donne maintenant son nom, son numéro de thread, `%gs`, `%fs` et son dernier appel système.

**Licence** : LexCore passe sous **GPL-3.0-or-later** (voir [Licence](#licence)).

Limites honnêtes : sous QEMU, un `.exe` par Wine prend encore plusieurs minutes (démarrage de `wineserver`, `services.exe`, `winedevice.exe`) ; les essais rapides de `make test` utilisent donc `portail natif`.

### v0.20 : wineboot, Wine prépare son « C: »

**`wine wineboot -i` tourne sur LexCore** : `wineserver`, `services.exe`, `explorer.exe`, `winedevice.exe` et `rundll32.exe` démarrent, et le dossier de Wine (`drive_c`, `dosdevices`, le registre) se remplit. Pour y arriver, LexCore a appris :
- **les arguments et l'environnement rangés comme sous Linux** (en ordre croissant sur la pile) : `wine-preloader` calcule leur taille par différence d'adresses ;
- **`clone` façon `vfork`** (`CLONE_VM | CLONE_VFORK`), utilisé par `posix_spawn` de glibc ;
- **trois segments TLS** par thread (`set_thread_area(-1)`) : glibc et Wine en veulent chacun un ;
- **les liens symboliques** sur ext2 (`symlink`, `readlink`, `lstat`, suivis dans les chemins, 40 sauts au plus) : `dosdevices/c:` en est un ;
- **les sockets nommées** sont de vraies sockets sur le disque (`ls -l` montre `s`) ;
- **1024 descripteurs** par processus, comme `ulimit -n` sous Linux ;
- **un fichier effacé mais encore ouvert garde ses données** jusqu'à la dernière fermeture (`wineserver` le fait pour ses fichiers temporaires) ; `stat` rend le vrai nombre de liens ;
- **`/proc/meminfo`, `/proc/stat`** (fabriqués par le noyau à la lecture) et **`/sys/devices/system/cpu`** (un processeur) : Wine y lit la mémoire et le processeur à annoncer aux programmes Windows. `free` et `nproc` marchent aussi ;
- **`sysinfo`, `getrusage`, `sched_setaffinity`, `sync`, `syncfs`**, et `fsync` vide vraiment le cache du disque.

**LexCore va plus vite** (mesuré avec `Ctrl+T`, qui montre maintenant le temps et les attentes de chaque programme) :
- les attentes (tubes, sockets, `poll`, `epoll`, `waitpid`, clavier) sont **réveillées tout de suite** par celui qui écrit ou ferme, au lieu d'attendre le prochain tic de 10 ms ;
- le **cache des blocs passe de 1 à 16 Mo**, le pilote lit et écrit **plusieurs secteurs par commande**, et il ne vide plus le cache du disque après chaque secteur (seulement pour `sync`/`fsync` et toutes les 2 secondes, comme Linux). Le temps passé dans le pilote de disque a chuté de 36,6 s à 10,8 s sur le même essai.

Sans affichage, Wine utilise son **pilote d'affichage vide** : le registre de départ `/etc/wine/user.reg` (`"Graphics"="null"`) est à copier dans le dossier de Wine avant `wineboot`.

Limites honnêtes :
- sous QEMU, `wineboot -i` reste **très lent** (plusieurs minutes) : il écrit tout le registre de Windows à travers des milliers d'échanges avec `wineserver` ;
- les sockets réseau (`AF_INET`) ne sont pas encore là ; Wine s'en passe pour l'instant ;
- `Ctrl+T` compte le temps du noyau avec les programmes (les appels système tournent interruptions coupées).

### v0.19 : Wine démarre sur LexCore

**Les premiers programmes de Wine tournent sur LexCore.** Wine 10.0, compilé par nous en 32 bits sans X11 (voir [`wine/LISEZMOI.md`](wine/LISEZMOI.md)), est copié sur le disque dans `/opt/wine` :

```
/ # /opt/wine/bin/wine --version
wine-10.0
/ # /opt/wine/bin/wineserver -f -p -d1 &
wineserver: starting (pid=142)
/ # /opt/wine/bin/wineserver -k
wineserver: exiting (pid=142)
```

Pour y arriver, le noyau a appris ce que le journal `trace` et les messages de Wine ont réclamé :
- **les verrous de fichiers** (`fcntl` `F_SETLK`, `F_GETLK`, `F_SETLKW`, en 32 et 64 bits, plus les verrous `OFD`). `wineserver` s'en sert pour être seul : le verrou d'un autre est refusé (`EAGAIN`), `F_GETLK` dit qui le tient, un `close` le lâche, et `F_SETLKW` attend ;
- **les permissions gardées sur le disque** : `mkdir` et `open` respectent le mode demandé et `umask`, `chmod` et `fchmod` les changent, `stat` les rend. `wineserver` refuse un dossier que d'autres pourraient lire. Elles ne sont pas encore *appliquées* : tout le monde est `root` ;
- **`readlink` et un petit `/proc`** : `/proc/self`, `/proc/<pid>/exe` et `/proc/<pid>/cwd`. Wine trouve ses bibliothèques grâce à `/proc/self/exe` ;
- **`statfs` / `fstatfs`** (la place sur le disque ext2) ;
- **`mkdir` sur un dossier existant** rend `EEXIST` (`mkdir -p` en a besoin).

Le disque de LexCore passe à **2 Go** pour faire de la place à Wine (160 Mo sans infos de débogage). Wine n'y est copié que s'il a été construit avec `wine/construire.sh` : sans lui, LexCore se construit comme avant.

Limites honnêtes :
- seuls `wine --version` et `wineserver` sont essayés. Lancer un vrai `.exe` dans Wine (`wineboot`, `wine cmd.exe`) est la prochaine étape, et d'autres manques apparaîtront ;
- la socket de `wineserver` apparaît comme un fichier ordinaire dans `ls` ;
- `/proc` ne connaît que `self`, `exe` et `cwd`.

### v0.18 : minuteries, noyau en haut, mémoire à la demande

**Le temps, au plus près.**
- **Une horloge fine** : `clock_gettime` lit le compteur du PIT, avec un pas de 838 ns au lieu du tic de 10 ms, et ne recule jamais. `clock_getres` et `gettimeofday` suivent.
- **`nanosleep` et `clock_nanosleep`** ne réveillent jamais plus tôt que demandé, et `TIMER_ABSTIME` marche sur `MONOTONIC` comme sur `REALTIME`. Quand un signal coupe l'attente, le temps qui restait est rendu.
- **`alarm`, `setitimer`, `getitimer`** : `ITIMER_REAL` (`SIGALRM`), `ITIMER_VIRTUAL` (temps passé dans le programme, `SIGVTALRM`) et `ITIMER_PROF` (`SIGPROF`). Comme Linux, un enfant de `fork` n'en hérite pas.

**Le noyau a déménagé dans le haut de la mémoire.**
- **Avant**, LexCore occupait les 8 premiers Mo de chaque espace mémoire. **Maintenant**, il est chargé à 1 Mo mais tourne à `0xC0100000`, comme Linux i386 : un petit bout de démarrage pose une pagination provisoire en grandes pages de 4 Mo, puis saute en haut.
- **Tout le bas** (`0x10000` à `0xBFFFFFFF`) appartient aux programmes. C'est là que vont les `.exe` Windows (`0x400000`) et que le preloader de Wine réserve ses zones.
- **`mmap` a appris** :
  - `MAP_FIXED` dans la mémoire basse (sous `0x10000` : `EPERM`, comme `vm.mmap_min_addr`) ;
  - `MAP_FIXED_NOREPLACE` (`EEXIST`) ;
  - une adresse suggérée libre est prise ;
  - une place libre est cherchée en sautant ce que le programme a réservé lui-même.
- **La mémoire anonyme est donnée à la demande.** `mmap` ne fait que promettre les pages, et la première lecture ou écriture les crée, à zéro. Ça vaut aussi pour une page que le noyau touche pendant un appel système, et `fork` garde les promesses séparées. Sur 256 Mo de RAM, un programme peut réserver 1 Go et en allouer 192 Mo :

```
  [ok]    MAP_FIXED a 0x10000 et 0x400000 ; sous 0x10000 : EPERM (comme Linux)
  [ok]    1 Go reserve + 192 Mo alloues sur 256 Mo de RAM : pages creees seulement a l'usage
  [ok]    setitimer 50 ms coupe nanosleep(2 s) : EINTR, il restait ~1,95 s
```

Limites honnêtes :
- le réveil se fait toujours au tic de 10 ms, donc un `nanosleep(1 ms)` dure environ 10 ms (jamais moins que demandé) ;
- les minuteries POSIX (`timer_create`) et `timerfd` ne sont pas encore là ;
- `mprotect` ne protège toujours pas ;
- s'il n'y a plus de RAM au moment où une page promise est touchée, le programme est arrêté.

### v0.17 : poll, select, epoll et eventfd

Un programme C ordinaire compilé pour Linux avec `gcc -m32 -static` (glibc) démarre et tourne sur LexCore sans aucune modification : `printf`, `malloc`, `fopen`, `fscanf`, virgule flottante, etc. Ils peuvent aussi lancer d'autres programmes avec `fork`, `execve` et `waitpid` : `lsh`, un mini-shell Linux ordinaire, tourne sur LexCore. Et ils peuvent créer, écrire, renommer et supprimer des fichiers et des dossiers : le disque ext2 reste parfaitement sain aux yeux de `e2fsck`, l'outil officiel de Linux. Voir `linux/`.

Et surtout, **le vrai BusyBox** (le paquet officiel Debian i386, sans aucune modification) tourne sur LexCore : son shell `ash` avec les tubes, les redirections et les boucles, plus `ls`, `grep`, `sed`, `awk`, `vi`, `wc` et 270 autres outils Linux.

```
lexcore> sh -i
~ # cat /lexos/portail.txt | grep -i windows | tr a-z A-Z
  - PE  (COMMENCE PAR "MZ")        -> MONDE WINDOWS
MONDE WINDOWS: LES .EXE ROULENT DIRECTEMENT SUR LEXCORE, SANS REDEMARRER.
               ENSUITE    : WINE, POUR DES MILLIERS D'APPLICATIONS WINDOWS.
~ # seq 1 1000 | grep 7 | wc -l
271
```

**Attendre plusieurs choses à la fois** : les boucles d'événements (celle de Wine comme celles de presque tous les serveurs) reposent là-dessus.
- `poll`, `ppoll`, `select`, `pselect6` (avec le masque de signaux posé seulement pendant l'attente, comme Linux) ;
- **`epoll`** (`epoll_create1`, `epoll_ctl`, `epoll_wait`, `epoll_pwait`) : par niveau, **`EPOLLET`** (déclenché par front) et `EPOLLONESHOT`. Chaque objet (tube, socket, eventfd, console) compte ses fronts dans les deux sens : des données arrivent (`EPOLLIN`), de la place revient (`EPOLLOUT`). Une nouvelle arrivée est un nouveau front même s'il restait des octets non lus, et lire ne crée pas de front `EPOLLIN`, exactement comme Linux. Un `close` retire le descripteur de tous les epoll ; un epoll peut en surveiller un autre ;
- **`eventfd`** (compteur, mode sémaphore, sans attente).

```
  [ok]    EPOLLET : un seul rapport par front, meme s'il reste des donnees
  [ok]    EPOLLET : nouvelle donnee = nouveau front ; tout lu jusqu'a EAGAIN = silence
  [ok]    EPOLLOUT + EPOLLET : un front au debut, puis quand le lecteur fait de la place
```

Limites honnêtes : les attentes se réveillent toutes les 10 ms pour regarder (pas encore de file d'attente qui réveille exactement au bon moment) ; pas encore de `timerfd` ni de `signalfd`.

**Les sockets Unix fonctionnent** (`AF_UNIX`), le moyen par lequel wineserver parle aux programmes Wine :
- `socketpair`, et un vrai serveur : `bind` (un chemin dans `/tmp`, ou un nom abstrait), `listen`, `accept4`, `connect`, entre deux processus ;
- `SOCK_STREAM` (flot d'octets), `SOCK_SEQPACKET` et `SOCK_DGRAM` en paire (messages entiers, `MSG_TRUNC`) ;
- **`SCM_RIGHTS`** : envoyer un descripteur ouvert (fichier, tube, autre socket) à un autre processus avec `sendmsg` / `recvmsg`. Le descripteur « en vol » garde une référence : l'envoyeur peut le fermer tout de suite. Si le message n'est jamais lu, la référence est rendue quand la socket se ferme. Place trop petite : `MSG_CTRUNC` ;
- `SO_PEERCRED` (le pid de l'autre bout), `getsockname` / `getpeername`, `shutdown`, `poll`, `FIONREAD`, `MSG_PEEK` / `MSG_DONTWAIT` / `MSG_WAITALL` / `MSG_NOSIGNAL`, et l'ancienne porte `socketcall`.

```
  [ok]    SCM_RIGHTS : un tube envoye a un autre processus, ferme par l'envoyeur
  [ok]    message jamais lu : le tube en vol est ferme (EPIPE pour l'ecrivain)
  [ok]    200000 octets d'un processus a l'autre, dans l'ordre
```

Limites honnêtes : pas de réseau (seulement `AF_UNIX`) ; les datagrammes nommés (`sendto` vers une adresse) ne sont pas encore là ; `SCM_CREDENTIALS` non plus ; une socket envoyée dans sa propre connexion et jamais lue n'est jamais libérée (Linux a un ramasse-miettes pour ce cas).

**La mémoire partagée fonctionne** (`mmap` avec `MAP_SHARED`), comme s'en servent wineserver et les programmes Wine pour se parler :
- anonyme : après `fork`, parent et enfant voient la même mémoire (et un verrou `pthread` `PTHREAD_PROCESS_SHARED` y marche entre deux processus) ;
- fichier : tous les processus qui associent le même fichier voient les mêmes pages ; `msync` ou le dernier `munmap` remet le contenu dans le fichier ;
- un fichier supprimé mais encore ouvert reste partageable par son descripteur (les fichiers temporaires de wineserver).
- `shm_open` : de la mémoire partagée nommée dans `/dev/shm`.

**`/dev/null`, `/dev/zero`, `/dev/urandom`** sont faits par le noyau (lire, écrire, `stat`, `mmap` de `/dev/zero`) : `> /dev/null` marche enfin dans BusyBox. **`/tmp`** (1777) et **`/dev/shm`** sont vidés à chaque démarrage, comme le `tmpfs` de Linux ; ils sont encore sur le disque, un vrai `tmpfs` en mémoire viendra plus tard. LexCore ne vérifie pas encore les permissions des fichiers (un seul utilisateur).

Chaque page physique compte ses propriétaires : elle n'est rendue qu'au dernier. Limite : `read`/`write` sur un fichier associé ne voient les changements faits en mémoire qu'après `msync` ou le dernier `munmap`.

**Le journal des appels système** (`trace` dans lexsh), notre `strace` maison pour l'étape 2d :
```
lexcore> trace tout          chaque appel des programmes, avec son résultat
[trace] args 128 : brk(0, 2D, 3F) = 80EC000
[trace] args 128 : set_thread_area(BFFFFE60, 0, 3F) = 0
[trace] args 128 : rseq(80EC320, 20, 0) = -38
lexcore> trace manques       (par défaut) appels inconnus et options pas encore là
[trace] partage 27 : appel systeme Linux 180 inconnu de LexCore
lexcore> trace non           silence
```
Il a trouvé ses premiers manques tout seul : `pread64` (ajouté avec `pwrite64`) et `utimensat` (dont `touch` a besoin). `prctl` donne et change aussi le nom du processus (`PR_SET_NAME`), ce que fait Wine.

**Les threads fonctionnent** : `pthread_create`, `pthread_join`, verrous, conditions, attentes avec délai, variables `__thread`. Un thread est une tâche LexCore qui partage la mémoire, les fichiers et les signaux de son processus, avec sa propre pile, son propre TLS (`%gs`) et son propre masque de signaux, comme sous Linux. `futex` (la brique de base des verrous de la glibc) endort vraiment le thread jusqu'à son réveil, sans attente active. `exit()` dans n'importe quel thread, ou un signal mortel, arrête tout le processus. `pthread_exit` et `tgkill` (qui vérifie que le thread appartient bien au processus) sont essayés aussi.

**Disque de 256 Mo** (ext2 de 254 Mo, 32 groupes de blocs) : la place pour la suite (Wine pèse des centaines de Mo). Il était plein à 93 % avec l'ancien disque de 16 Mo.

```
  [ok]    4 threads x 100000 avec pthread_mutex : 400000 exactement
  [ok]    tgkill : signal vers un thread, ESRCH si le processus ne correspond pas
  [ok]    variables __thread separees (TLS par thread)
  [ok]    pthread_cond : producteur / consommateur (5050)
  [ok]    SIGTERM arrete un processus a 3 threads
```

Limites honnêtes : un seul processeur (les threads alternent, ils ne roulent pas en même temps) ; `execve` depuis un processus qui a plusieurs threads est refusé (`EAGAIN`) ; `clone(CLONE_VM)` sans thread (le `vfork` partagé de `posix_spawn`) et les futex PI / `WAKE_OP` ne sont pas encore là ; `madvise` est accepté comme simple conseil.

**Les programmes Linux dynamiques roulent** (compilés sans `-static`, comme presque tous les programmes d'une vraie distribution, et comme Wine). Le chargeur ELF reconnaît les programmes PIE et leur interpréteur : il place `/lib/ld-linux.so.2` en haut de la mémoire, qui démarre le premier, trouve `libc.so.6` et `libm.so.6` dans `/lib32` et les charge avec `open` + `mmap`, exactement comme sous Linux. Ces bibliothèques sont celles de Debian (paquet `libc6-i386`), sans modification.

```
/bin/dynamique : programme Linux dynamique (glibc partagee)
  charge : /lib32/libm.so.6         a 0xafea9000
  charge : /lib32/libc.so.6         a 0xafc6c000
  charge : /lib/ld-linux.so.2       a 0xaffc8000
```

Limites honnêtes : `mprotect` est vérifié mais ne protège pas encore les pages (lecture seule, non exécutable).

**Le premier programme Windows roule directement sur LexCore.** `bonjour.exe` est un vrai `.exe` (format PE 32 bits, compilé par mingw-w64, il roule aussi tel quel sur Windows). Le Portail le reconnaît à son en-tête `MZ`, le charge (sections, relocations, importations) et relie ses appels à `kernel32.dll` à des fonctions recréées par LexCore. Il se lance depuis `lexsh` ou depuis le shell Linux de BusyBox, comme n'importe quel programme :

```
lexcore> bonjour.exe un "deux trois"
Bonjour de Windows sur LexCore
Ligne de commande : bonjour.exe un "deux trois"
```

Ce qui existe vraiment aujourd'hui, côté Windows : 4 fonctions de kernel32 (`GetStdHandle`, `WriteFile`, `ExitProcess`, `GetCommandLineA`), des `.exe` 32 bits en mode console, sans la bibliothèque C de Windows. Un `.exe` qui demande une fonction absente est refusé avec un message clair (`Portail : KERNEL32.dll!X n'existe pas encore dans LexCore`). Le chemin vers les vraies applications passe par Wine (étapes 2 et 3).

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
| `src/tache.c` | Tâches, ordonnanceur préemptif (tourniquet de 10 ms ; une tâche qui se réveille passe devant), sommeil, **threads** (TLS et masque de signaux par thread), `futex` | ✅ |
| `src/disque.c` | Le disque : AHCI d'abord, sinon le pilote ATA (IDE) en PIO, gardé en secours ; le verrou du disque | ✅ |
| `src/ahci.c` | Pilote AHCI (SATA) : la carte copie elle-même (DMA) et prévient par interruption | ✅ |
| `src/pci.c` | Le bus PCI : trouver les cartes (disque, écran, réseau) | ✅ |
| `src/fichiers.c` | Système de fichiers ext2 en lecture et écriture (le format de Linux) : créer, écrire, tronquer, renommer, supprimer, dossiers ; cache de blocs | ✅ |
| `src/descripteurs.c` | Descripteurs partagés entre processus : console, fichiers et **tubes** (`pipe`) | ✅ |
| `src/signaux.c` | **Signaux POSIX** : `sigaction`, `kill`, masques, cadre de pile identique à Linux, `sigreturn`, `SA_RESTART` | ✅ |
| `src/clavier.c` | **Clavier** PS/2 : Québec, AZERTY, américain ; touches mortes, AltGr, UTF-8 | ✅ |
| `src/terminal.c` | **Terminal** (tty) : `termios`, mode ligne / brut, Ctrl+C, groupes de processus au premier plan | ✅ |
| `src/temps.c` | Heure réelle (horloge CMOS du PC) pour dater les fichiers | ✅ |
| `src/entree.c` | Touches du clavier et du port série | ✅ |
| `src/shell.c` | `lexsh` : `aide`, `ls`, `cat`, `taches`, `mem`, `disque`, `clavier`, `trace` | ✅ |
| `src/verrous.c` | Verrous de fichiers (`fcntl` POSIX et OFD) | ✅ |
| `src/veille.c` | `epoll` (niveau, `EPOLLET`, `EPOLLONESHOT`) et `eventfd` | ✅ |
| `src/prises.c` | Sockets Unix : connexions, messages, descripteurs en vol (`SCM_RIGHTS`) | ✅ |
| `src/partage.c` | Mémoire partagée (`MAP_SHARED`) : pages communes entre processus, réécriture dans le fichier | ✅ |
| `src/journal.c` | Journal des appels système (`trace`) : appels inconnus, options manquantes, ou tout | ✅ |
| `src/portail.c` | **Portail, monde Windows** : chargeur PE 32 bits (sections, relocations, importations), ponts `int 0x81`, kernel32 minimal | 🟡 |
| `src/processus.c` | Chargeur ELF (statique, PIE, interpréteur `ld-linux.so.2`), pile de démarrage Linux (argc, argv, envp, auxv), anneau 3 | ✅ |
| `src/appels.c` | **Couche de compatibilité Linux** : ~100 appels système i386 (`fork`/`clone`, `execve`, `waitpid`/`wait4`, `pipe`, `dup2`, `fcntl`, `chdir`, `open`/`write`/`unlink`/`mkdir`/`rename`/`getdents64`, `brk`, `mmap2`, TLS, `uname`, `stat64`, horloge…) | ✅ |
| `programmes/` | Programmes LexCore d'essai : `bonjour`, `compte`, `crash` | ✅ |
| `linux/` | Programmes Linux ordinaires (gcc + glibc) : `salut`, `lire`, `args`, `famille`, `fichiers`, `tubes`, `signaux`, `threads` (pthread), `dynamique` (sans `-static`), `lsh` (mini-shell), `endurance` (un tour d'endurance) | ✅ |
| `src/noyau.c` | `kmain` : démarre chaque pièce et lance les essais | ✅ |

## Licence

Copyright © 2026 Alex Marceau Prevost.

LexCore est un **logiciel libre** sous licence **GNU GPL version 3 ou ultérieure** (`GPL-3.0-or-later`) : tout le monde peut l'utiliser, l'étudier, le modifier et le partager, à condition que les versions partagées restent libres sous la même licence. Le texte complet est dans [`LICENSE`](LICENSE), et chaque fichier source commence par `SPDX-License-Identifier: GPL-3.0-or-later`.

Les programmes tiers placés sur le disque de LexCore gardent leur propre licence :
- **Wine** : GNU LGPL 2.1 ou ultérieure (avis et textes dans `/opt/wine/share/doc/wine/`, sources indiquées dans [`wine/LISEZMOI.md`](wine/LISEZMOI.md)) ;
- **BusyBox** : GNU GPL version 2 ;
- **la police Terminus** : SIL Open Font License 1.1 ([`polices/LICENCE-OFL.txt`](polices/LICENCE-OFL.txt)).

## Construire et lancer

Il faut Linux ou WSL (Debian) avec `gcc`, `gcc-multilib` (glibc 32 bits), `make`, `qemu-system-i386` et `mke2fs` (e2fsprogs), `curl` et `dpkg-deb` (pour récupérer BusyBox), `grub-pc-bin`, `xorriso` et `mtools` (pour le CD qui démarre par GRUB), `python3` et `netcat-openbsd` (pour les photos de l'écran).
Le contenu du dossier `racine/` est copié sur le disque virtuel `build/disque.img`. Sous WSL, la copie de travail se fait dans `~/.cache/lexcore/racine` (système de fichiers Linux) : l'antivirus de Windows retirait parfois un `.exe` de Wine copié sur `C:`.

```sh
make        # construit build/lexcore.bin
make run    # ouvre LexCore dans QEMU
make test   # démarre sans écran, tape des commandes, puis vérifie le disque avec e2fsck (et test-pio, test-panne)
make test-wine  # plus lent : bonjour.exe et cmd.exe par Wine, puis le Bloc-notes sous X (à rouler avant chaque version)
make test-endurance MINUTES=20  # LexCore tourne 20 minutes, tour après tour ; la mémoire ne doit pas bouger
make test-endurance-wine MINUTES=20  # pareil, avec bonjour.exe et cmd.exe par Wine un tour sur cinq
make test-endurance-x MINUTES=20  # les gros essais : charge graphique, Portail, une photo par tour
```

`make test` échoue tout seul (code différent de 0) si LexCore ne finit pas de démarrer, si un essai affiche `[ECHEC]` ou `PANIQUE`, ou si les commandes tapées ne sont pas toutes passées. Il attend que LexCore soit prêt avant de taper : `make test ATTENTE=240 DUREE=600` laisse plus de temps à une machine lente.

### Essais automatiques sur GitHub (CI)

À chaque envoi sur `main` et à chaque demande de fusion, GitHub construit LexCore et roule les mêmes essais qu'avant une version : le badge en haut de la page devient vert quand tout passe. Le fichier est [`.github/workflows/essais.yml`](.github/workflows/essais.yml).

- Tout roule dans **Debian 13** (trixie), la même que sous WSL.
- **Étapes :** construction sans avertissement, `make test` (avec le pilote PIO et e2fsck), puis `make test-wine`.
- **Wine** est compilé par GitHub depuis ses sources officielles, signature GPG et SHA-256 vérifiées (`wine/construire.sh`). Aucun fichier de Microsoft, aucun Wine tout fait. Wine et son dossier préparé (`wineboot`) sont gardés en cache : seule la première fois est longue (environ une heure), ensuite le cache sert tant que `wine/construire.sh` ne change pas.
- **Les journaux** (`test.txt`, `test-pio.txt`, `test-wine.txt`, `test-blocnotes.txt`) et les photos du Bloc-notes sont joints à chaque exécution, pour comprendre un échec.
- **Chaque nuit**, un deuxième fichier ([`.github/workflows/endurance.yml`](.github/workflows/endurance.yml)) fait tourner, sur trois machines en même temps, `make test-endurance`, `make test-endurance-wine` et `make test-endurance-x` pendant 30 minutes.
- **Limite honnête :** les machines de GitHub sont plus lentes et partagées. Les essais ont des délais plus longs là-bas, mais un essai qui dépend du temps peut un jour échouer par hasard : on relance, et si ça revient, c'est un vrai problème à chercher.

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
6. 🟡 Couche de compatibilité Linux : programmes statiques glibc ✅, `fork`/`execve`/`waitpid` ✅, écriture sur disque ✅, tubes et dossier courant ✅, BusyBox ✅, terminal et signaux ✅, clavier français ✅, bibliothèques dynamiques ✅, threads ✅, sockets Unix ✅, `poll`/`epoll` ✅, minuteries ✅ ; à venir : ce que Wine demandera
7. 🟡 Portail LexOS, monde Windows (voir [Architecture du Portail](#architecture-du-portail)) :
   - étape 0 ✅ vision au clair ;
   - étape 1 ✅ premier `.exe` natif (chargeur PE, kernel32 minimal : 4 fonctions) ;
   - étape 2 : un côté Linux assez fort pour Wine — a. bibliothèques dynamiques ✅ ; b. threads (`clone`, `futex`, TLS) ✅ ; c. mémoire partagée ✅, journal `trace` ✅, sockets Unix avec `SCM_RIGHTS` ✅, `poll`/`select`/`epoll`/`eventfd` ✅, minuteries et `MAP_FIXED` bas ✅ ; d. ce que Wine demande : verrous, permissions, `/proc/self/exe` ✅, `wine --version` et `wineserver` ✅ ;
   - étape 3 ✅ Wine en mode console, branché au Portail : `wineboot -i` ✅, `bonjour.exe` et `cmd /c echo` par Wine ✅, le Portail confie les `.exe` à Wine ✅ (le chargeur maison reste en secours) ;
   - étape 3b, blindage (en cours : Portail strict ✅, audit des pointeurs ✅, copie qui rend `EFAULT` ✅, orphelins libérés au démarrage ✅, limites par processus ✅, vrais utilisateurs et Wine sous l'utilisateur `wine` ✅, l'enclos ✅, l'essai chaos ✅) : que les deux mondes ne puissent pas se nuire. Limites par processus (mémoire, processeur, fichiers ouverts) que LexCore fait respecter ; permissions de fichiers appliquées et un utilisateur à part pour Wine ; un Portail qui refuse proprement tout fichier douteux (ELF ou `.exe` tronqué, invalide, piégé), avec un essai pour chaque cas; au démarrage, libérer les fichiers « orphelins » (effacés mais encore ouverts quand la machine a été coupée), comme Linux ;
   - étape 4 ✅ graphisme : l'écran graphique et `/dev/fb0` ✅, la souris ✅, le serveur X ✅, le Bloc-notes de Wine sous X ✅, le gestionnaire de fenêtres (twm) ✅ ;
   - l'habillage LexOS-pro (choix d'Alex) : le fond d'écran et le gestionnaire de fenêtres de LexOS ✅, la barre des tâches ✅ ;
   - les **gros essais d'endurance** ✅ (idée d'Alex) : plein d'applications animées et le Bloc-notes de Wine ouverts, des allers-retours par le Portail sous cette charge, et une photo de l'écran à chaque retour (ni noir, ni figé) ; le film viendra plus tard. À refaire sur un vrai PC (étape 4b) : un écran noir vient souvent du pilote graphique de la vraie carte, que QEMU ne simule pas ;
   - étape 4b, vrai PC : démarrer LexCore depuis une **clé USB**, sans toucher au disque de l'ordinateur. Il faut le démarrage UEFI (GRUB), un pilote de disque moderne (AHCI, puis NVMe) et le clavier USB. Une partition sur le disque, seulement quand tout marche sur la clé ;
   - étape 5 : vers les jeux (64 bits, souris, son, réseau, Vulkan, DXVK), à discuter avant de commencer.
8. ⬜ Habillage LexOS-pro
