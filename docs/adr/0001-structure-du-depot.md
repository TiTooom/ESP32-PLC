# ADR-0001 : structure du dépôt

**Date** : 2026-11-27
**État** : accepté

## Contexte
L'outil réunit un firmware embarqué, une interface web et des descriptions de cartes.

## Décision
Un dossier par partie : `firmware/`, `profils-cartes/`, `editeur-web/`, `tests/`, `docs/`.

## Conséquences
- Ajouter une carte ne touche que `profils-cartes/`.
- Le contrat entre l'éditeur et le moteur est décrit dans `docs/`.
