# Arbeitsregeln für custoshome-registry

[English](AGENTS.md) · **Deutsch**

Hier gelten die Regeln der Familie: [basis-app/AGENTS.de.md](https://github.com/motom001/basis-app/blob/main/AGENTS.de.md) (Sprache, Commits und Pull Requests, Issues, Personas, Releases, niemals persönliche Daten, Kosten, gemeinsame Grundlage). Diese Datei ergänzt nur, was diesem Repository eigen ist.

## Eigen in diesem Repository

- Was mehr als eine App braucht, kommt als Paket in `basis-app`, nicht hierher.
- Personas, Labels und Meilensteine folgen mit den ersten Issues.
- Ein Paket, das etwas Neues von CustosHome braucht (eine Inhaltsart, eine Host-Funktion wie `net_header`), geht erst hinaus, wenn das CustosHome-Image veröffentlicht ist, das es bietet (`ghcr.io/motom001/custoshome:next`). Die Reihenfolge: erst CustosHome (mit dem neueren `@basis-app/packages` oder der Art in `registry.yaml`), dann die Registry. `npm run check` prüft das (`scripts/published-app.mjs`).
