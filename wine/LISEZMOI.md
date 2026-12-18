# Wine dans LexCore

Le monde Windows de LexCore s'appuie sur **[Wine](https://www.winehq.org/)**, un projet libre qui réécrit l'API Windows. **Aucun code ni fichier de Microsoft** n'est utilisé.

- **Version :** Wine 10.0, sources officielles de `dl.winehq.org`.
- **Vérification :** la signature GPG d'Alexandre Julliard (empreinte `DA23 579A 74D4 AD9A F9D3 F945 CEFA C8EA AF17 519D`) et le SHA-256 `c5e0b3f5f7efafb30e9cd4d9c624b85c583171d33549d933cd3402f341ac3601`.
- **Construction :** 32 bits (i386), sans X11, son, OpenGL, Vulkan ni GStreamer. C'est un Wine « console », le plus petit possible pour démarrer sur un noyau neuf.
- **Licence :** Wine est distribué sous la **GNU LGPL 2.1 ou plus récente**. Ses fichiers de licence (`LICENSE`, `COPYING.LIB`, `AUTHORS`) sont copiés avec lui sur le disque, dans `/opt/wine/share/doc/wine/`. Wine n'est pas modifié ; ses sources exactes sont celles indiquées ci-dessus.

Pour le reconstruire : `bash wine/construire.sh` (environ 4 minutes avec 20 cœurs), puis `make` dans LexCore.
