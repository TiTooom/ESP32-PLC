# ESP32 PLC

Transformer un ESP32 en **automate programmable**, programmé directement depuis un
navigateur web.

> Projet en cours de conception : pas encore de code utilisable.

## Objectifs

- **Programmation en ligne** : l'éditeur est une page web servie par l'ESP32 lui-même,
  rien à installer sur le PC.
- **Langages combinables** : ladder, Grafcet et blocs de code dans un même programme.
- **Cycle de scrutation** déterministe (lecture des entrées → programme → écriture des
  sorties), comme un automate industriel.
- **Fiabilité** : temps de cycle surveillé, programme vérifié avant chargement, sorties
  au repos en cas de défaut.
- **Toutes les cartes ESP32** (ESP32-S3 en priorité) : un profil de carte décrit les
  entrées, sorties, expandeurs et réseau, sans toucher au code.
- **Visualisation en direct** des variables et des étapes depuis l'éditeur.

## Structure du dépôt

| Dossier | Contenu |
|---|---|
| [firmware/](firmware/) | Moteur de l'automate et pilotes (PlatformIO) |
| [profils-cartes/](profils-cartes/) | Un profil par carte |
| [editeur-web/](editeur-web/) | Éditeur ladder et Grafcet |
| [tests/](tests/) | Tests sur PC |
| [docs/](docs/) | Décisions d'architecture et formats |

## Compiler

Avec [PlatformIO](https://platformio.org/) :

```sh
cd firmware
pio run          # compiler pour ESP32-S3
pio test -e pc   # tests sur PC
```

Détails dans [firmware/](firmware/).

## Cartes visées

| Carte | État |
|---|---|
| Waveshare ESP32-S3-POE-ETH-8DI-8RO (8 entrées, 8 relais, Ethernet PoE) | prévue |
| ESP32-S3-DevKitC-1 | prévue |
| Autres ESP32 (S2, C3, C6...) | ensuite |

## Feuille de route

1. Moteur : cycle de scrutation, image des entrées / sorties, blocs de base
   (temporisations, compteurs, fronts), profils de cartes, testé sur PC.
2. Éditeur ladder web et visualisation en direct.
3. Éditeur Grafcet.
4. Blocs de communication (Modbus, OPC UA, TCP...).

## Sécurité

Ce n'est pas un automate de sécurité : les arrêts d'urgence doivent rester câblés en
dehors de l'ESP32.
