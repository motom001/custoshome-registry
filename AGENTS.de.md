# Arbeitsregeln für custoshome-registry

[English](AGENTS.md) · **Deutsch**

Hier gelten die Regeln der Familie: [basis-app/AGENTS.de.md](https://github.com/motom001/basis-app/blob/main/AGENTS.de.md) (Sprache, Commits und Pull Requests, Issues, Personas, Releases, niemals persönliche Daten, Kosten, gemeinsame Grundlage). Diese Datei ergänzt nur, was diesem Repository eigen ist.

## Eigen in diesem Repository

- Was mehr als eine App braucht, kommt als Paket in `basis-app`, nicht hierher.
- Personas, Labels und Meilensteine folgen mit den ersten Issues.
- Ein Paket mit einer neuen Inhaltsart geht erst hinaus, wenn das CustosHome-Image veröffentlicht ist, das die Art kennt (`ghcr.io/motom001/custoshome:next`). Die Reihenfolge ist also: erst CustosHome, dann die Registry mit der Art in `registry.yaml`. `npm run check` prüft das (`scripts/published-kinds.mjs`).
