# DomusPagina

Lässt deinen Assistenten die kleinen Seiten deines Zuhauses über CustosHome betreuen: Dateien lesen, eine neue Fassung veröffentlichen, ins Protokoll sehen. [DomusPagina](https://github.com/motom001/domuspagina) betreibt alle diese Seiten in einem Container; für die Werkzeuge gelten die Rechte-Matrix, die Bestätigungen und das Protokoll von CustosHome.

## Einrichten

1. Öffne in DomusPagina **Werkbank → Assistent** und leg einen Schlüssel an (`dpai_…`). Er wird nur einmal gezeigt.
2. Installiere dieses Paket in CustosHome, trag die Adresse ein (zum Beispiel `http://192.168.1.40:3000`, ohne `/mcp`) und füg den Schlüssel ein. Er wird versiegelt gespeichert und nie wieder gezeigt.
3. **Verbindung testen** zeigt, ob CustosHome DomusPagina mit dem Schlüssel erreicht.

## Werkzeuge

Sie heißen `domuspagina.sites.<werkzeug>`.

- **Lesende** (`list_sites`, `list_files`, `read_file`, `show_log`): für eine neue Verbindung offen.
- **Ändernde** (`publish_files`, `upload_link`, `restart_site`, `go_back`): sieht eine neue Verbindung nicht. Erlaube sie in der Rechte-Matrix; dann zeigt jeder Aufruf eine Vorschau und wartet auf deine Bestätigung.

`publish_files` schickt nur die geänderten Dateien. Eine ganze ZIP-Datei (höchstens 50 MB) geht mit `upload_link` über CustosHome: Der Assistent schickt sie an eine Adresse von CustosHome, du siehst unter **Rückfragen** Name und Größe, und nach deinem Ja gibt CustosHome sie weiter. Erreicht der Assistent diese Adresse nicht, ziehst du die Datei selbst in die Anfrage. Eine neue Fassung übernimmt erst, wenn sie antwortet, und die früheren Fassungen bleiben.

Der Assistent kann keine Seite entfernen und sieht nie geheime Einstellungen wie Schlüssel; die trägt ein Mensch in DomusPagina ein.
