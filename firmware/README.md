# firmware

Moteur de l'automate et pilotes (projet PlatformIO). Le moteur reste à écrire :
`src/main.cpp` est un point d'entrée vide.

Plateforme figée : pioarduino 55.03.311 (Arduino-ESP32 3.3.11).

| Environnement | Cible |
|---|---|
| `esp32s3` (par défaut) | ESP32-S3-DevKitC-1 N16R8, console sur le port USB « UART » |
| `esp32s3_usb` | ESP32-S3 N16R8, console sur l'USB natif |
| `pc` | Tests sur PC, sans carte (g++ requis) |

Depuis ce dossier :

```sh
pio run                       # compiler
pio run -e esp32s3 -t upload  # envoyer sur la carte (non essayé)
pio test -e pc                # lancer les tests sur PC
```

Dans VS Code, ouvrir ce dossier pour que l'extension PlatformIO le détecte.
