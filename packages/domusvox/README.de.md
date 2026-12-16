# DomusVox

Lässt deinen Assistenten DomusVox über CustosHome nutzen: dieselben Werkzeuge wie der MCP-Server von DomusVox (Räume, Wände, Fenster, Möbel, Geräte, der Sicherungskasten, die Prüfungen des Hauses), aber hinter der Rechte-Matrix, der Bestätigung jedes Vorschlags und dem Protokoll von CustosHome. Eine Verbindung in claude.ai reicht für DomusVox und alle anderen Systeme des Zuhauses.

## Einrichten

1. Öffne in DomusVox **Werkbank → KI-Assistenten** und leg unter **Einer KI Zugang geben** einen Zugang an, zum Beispiel `CustosHome`. Wähle **Lesen** oder **Vorschlagen**, wenn der Assistent auch Änderungen vorschlagen darf. Hake **Sicherungskasten und Stromkreise** nur an, wenn er die Elektrik sehen soll.
2. Kopiere den ganzen Block unter **Zugang für CustosHome** (oder nur den Schlüssel `dvxai_…`); DomusVox zeigt ihn nur einmal.
3. Installiere dieses Paket in CustosHome und füg den Block unter **Einstellungen** in **KI-Schlüssel** ein. CustosHome nimmt daraus den Schlüssel, und auch die Adresse, wenn **Adresse von DomusVox** leer bleibt. Trag die Adresse (zum Beispiel `http://192.168.1.40:4173`, ohne `/mcp`) ein, wenn CustosHome DomusVox unter einer anderen Adresse erreicht als der im Block. Der Schlüssel wird versiegelt gespeichert und nie wieder gezeigt.
4. **Verbindung testen** zeigt, ob CustosHome DomusVox mit dem Schlüssel erreicht.

## Werkzeuge

Die Werkzeuge kommen von DomusVox und hängen davon ab, was der Schlüssel darf. Sie heißen `domusvox.house.<werkzeug>`, zum Beispiel `domusvox.house.describe_room` oder `domusvox.house.suggest_place`.

- **Lesende** (`list_homes`, `house_overview`, `describe_room`, `search_catalogue`, `house_state`, `check_house`, `list_rules`, `describe_fuse_box`, `list_suggestions`): für eine neue Verbindung offen.
- **Vorschlagende** (`suggest_place`, `suggest_part`, `suggest_circuit`, `suggest_remove`, `discard_suggestion`): sieht eine neue Verbindung nicht. Erlaube sie in der Rechte-Matrix; dann zeigt jeder Aufruf noch eine Vorschau und wartet auf deine Bestätigung. Selbst dann ändert sich am Haus nichts: DomusVox hält den Vorschlag getrennt, bis ein Mensch ihn unter **Werkbank → KI-Assistenten** annimmt.

DomusVox gibt nie die Adresse des Zuhauses, das Hausgedächtnis, Netzwerk- oder Kameraadressen weiter; den Sicherungskasten nur mit einem Schlüssel, der ihn teilt.
