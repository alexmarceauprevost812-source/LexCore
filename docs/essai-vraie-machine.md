# Essayer LexOS sur un vrai PC, avec une clé USB

LexOS démarre de la clé et roule **en mémoire**. Il n'installe rien. Les disques du PC sont **verrouillés en lecture seule** par LexCore.

> **C'est un premier essai.** Tout a été vérifié dans des machines virtuelles, jamais encore sur un vrai PC.
> Prends **un vieux PC qui ne contient rien d'important**. Pas ton Alienware, pas ton PC de travail.

## Ce qu'il te faut

- Un vieux PC avec un processeur Intel ou AMD et **au moins 1 Go de mémoire**.
- Une clé USB d'au moins 1 Go. **Tout ce qu'elle contient sera effacé.**
- Un clavier. Si le PC a une prise ronde (PS/2), un clavier rond est le plus sûr.
- Ton téléphone, pour prendre l'écran en photo.

## 1. Fabriquer le fichier

Sur ton PC, dans PowerShell :

```powershell
wsl -d Debian -- make -C /mnt/c/Users/Alexm/LexCore iso-cle
```

Le fichier est `C:\Users\Alexm\LexCore\build\lexos-cle.iso`.

## 2. L'écrire sur la clé

**Avant tout : débranche tes autres clés et tes disques USB.** Comme ça, tu ne peux pas te tromper.

**Avec balenaEtcher** (le plus simple) :
1. « Flash from file » : choisis `lexos-cle.iso`.
2. « Select target » : choisis ta clé. **Regarde son nom et sa taille : tout y sera effacé.**
3. « Flash! ». Attends que ce soit fini, puis retire la clé.

**Avec Rufus :**
1. Périphérique : ta clé. **Regarde son nom et sa taille.**
2. Sélection : `lexos-cle.iso`, puis « Démarrer ».
3. S'il demande le mode, choisis **« Écrire en mode Image DD »**.

Après, Windows peut dire que la clé est illisible et proposer de la formater. **Réponds non**, c'est normal.

## 3. Régler le vieux PC

Allume-le et pèse tout de suite plusieurs fois sur la touche du BIOS. C'est souvent `F2`, `Suppr`, `F10` ou `Échap`.

| Réglage | Quoi mettre | Pourquoi |
|---|---|---|
| Secure Boot | **Désactivé** | LexOS n'est pas signé |
| USB Legacy Support (ou « Legacy USB ») | **Activé** | Le BIOS fait passer le clavier et la souris USB pour du PS/2 |
| SATA Mode | **AHCI**, s'il y est déjà | Ne le change pas si un système est installé : il pourrait ne plus démarrer |

**Note ce que tu changes**, pour le remettre après. Sauvegarde et redémarre.

## 4. Démarrer sur la clé

1. Branche la clé et allume le PC.
2. Pèse sur la touche du menu de démarrage (souvent `F12`, `F11`, `F9` ou `Échap`) et choisis la clé.
3. Le menu de LexOS s'affiche. Le premier choix part tout seul après 10 secondes.
4. Des lignes défilent. Puis **« Le matériel trouvé par LexCore »** reste 6 secondes : **prends-le en photo.**
5. Le logo s'allume, puis le bureau s'ouvre.

![Le résumé du matériel, juste avant le bureau](essai-materiel.png)

Pour revoir ces lignes : clique sur Terminal, puis tape `materiel`.

## 5. Si ça ne marche pas

| Ce que tu vois | Quoi essayer |
|---|---|
| La clé n'est pas dans la liste | Une autre prise USB. Vérifie Secure Boot. Récris la clé |
| Écran noir après le menu | Redémarre et choisis **« LexOS, mode texte »** |
| « Mode texte » n'est pas dans le menu | Tu es en UEFI. Dans le menu de démarrage du PC, choisis la clé **sans** « UEFI » devant, ou active « Legacy » / « CSM » |
| Toujours rien | Essaie l'inverse : la clé **avec** « UEFI » devant |
| Le bureau s'ouvre, mais le clavier et la souris ne font rien | Regarde la ligne « Clavier » du résumé. Active « USB Legacy Support », essaie une autre prise, ou un clavier rond PS/2 |
| Les lignes arrêtent d'avancer | Attends 2 minutes, puis prends l'écran en photo |

## 6. Ce qu'il faut prendre en photo

1. **« Le matériel trouvé par LexCore »** : le plus important.
2. **Les lignes en rouge ou avec `[ECHEC]`**, s'il y en a.
3. **La dernière ligne à l'écran**, si ça gèle.
4. Le bureau, s'il s'ouvre. 🙂

Note aussi la marque et le modèle du PC, et si tu as démarré en BIOS ou en UEFI.

## 7. Arrêter

Le bouton d'arrêt, en haut à droite, puis « Éteindre », et clique une deuxième fois pour confirmer.

En UEFI, LexCore ne sait pas encore couper le courant. Garde alors le bouton du PC enfoncé 5 secondes. Il n'y a rien à perdre : tout était en mémoire.

Retire la clé, remets les réglages du BIOS comme avant, et ton PC repart comme d'habitude.

## Ce qui ne marche pas encore

- **Pas de pilote USB** : clavier et souris USB dépendent du BIOS.
- **Pas de Wi-Fi, de réseau, de son ni de Bluetooth.**
- **Pas de pilote de carte graphique** : l'image vient du BIOS, sans accélération.
- **Pas de Wine sur la clé** : le Bloc-notes et Fichiers sont pâles.
- **Rien n'est gardé** : tout ce que tu crées disparaît quand tu éteins.
- Sur un PC récent qui n'a plus de vieux minuteur (PIT), LexCore peut geler au démarrage.
