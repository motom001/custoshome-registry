# Mitmachen

[English](CONTRIBUTING.md) · **Deutsch**

Die Arbeitsregeln stehen in [AGENTS.de.md](AGENTS.de.md) und in [AGENTS.de.md der Basis-App](https://github.com/motom001/basis-app/blob/main/AGENTS.de.md). Kurz für Issues und Pull Requests:

## Wo ein Issue steht

Jedes Issue trägt den **Status** von GitHub (Feld oben am Issue), kein Label:

| Status             | Bedeutung                                         | Wer setzt ihn                                                     |
| ------------------ | ------------------------------------------------- | ----------------------------------------------------------------- |
| Draft              | neu, wird noch ausgearbeitet; keine Pull Requests | jedes neue Issue startet hier                                     |
| Backlog            | freigegeben und umsetzbar                         | nur Collaborators (oder ein Thread, wenn Thomas es dort freigibt) |
| Todo               | ein Thread hat es übernommen und plant            | dieser Thread                                                     |
| In progress        | wird gebaut                                       | wer den Entwurfs-Pull-Request mit `Closes #n` öffnet              |
| In review          | fertig, wartet auf CI oder Review                 | wer den Pull Request auf „Ready for review“ stellt                |
| Done / Not planned | erledigt oder verworfen                           | GitHub beim Merge / der Maintainer                                |

Deshalb wird jeder Pull Request **zuerst als Entwurf** geöffnet, mit `Closes #n` in der Beschreibung. Die CI weist einen Pull Request zurück, dessen Issue noch auf Draft steht, und die schweren Jobs starten erst bei „Ready for review“.

Per API (für Werkzeuge und Agenten): `gh api -X PATCH repos/<owner>/<repo>/issues/<n> -f status="Todo"`; erlaubte Namen aus `gh api repos/<owner>/<repo>/planning-statuses`; gelesen mit `gh api repos/<owner>/<repo>/issues/<n> --jq .status`.

Einzelheiten: [Lebenslauf eines Issues](https://github.com/motom001/basis-app/blob/main/docs/guides/issue-lifecycle.de.md).
