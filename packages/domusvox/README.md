# DomusVox

Lets your assistant use DomusVox through CustosHome: the same tools as DomusVox's own MCP server (rooms, walls, windows, furniture, devices, the fuse box, the house checks), but behind the rights matrix, the confirmation of every suggestion and the log of CustosHome. One connection in claude.ai is enough for DomusVox and every other system of the home.

## Set up

1. In DomusVox open **Workbench → AI assistants** and under **Give an AI access** create an access named for example `CustosHome`. Choose **Read**, or **Suggest** if the assistant may also suggest changes. Tick **Fuse box and circuits** only if it should see the electrics.
2. Copy the key (`dvxai_…`); DomusVox shows it only once.
3. In CustosHome install this package and enter under **Settings** the address (for example `http://192.168.1.40:4173`, without `/mcp`) and the key. The key is stored sealed and never shown again.

## Tools

The tools come from DomusVox and depend on what the key may do. They appear as `domusvox.house.<tool>`, for example `domusvox.house.describe_room` or `domusvox.house.suggest_place`.

- **Reading** (`list_homes`, `house_overview`, `describe_room`, `search_catalogue`, `house_state`, `check_house`, `list_rules`, `describe_fuse_box`, `list_suggestions`): open to a new connection.
- **Suggesting** (`suggest_place`, `suggest_part`, `suggest_circuit`, `suggest_remove`, `discard_suggestion`): a new connection does not see them. Allow them in the rights matrix; then each call still shows a preview and waits for your confirmation. Even then nothing in the house changes: DomusVox keeps the suggestion apart until a person accepts it under **Workbench → AI assistants**.

DomusVox never passes on the address of the home, the house memory, network or camera addresses; the fuse box only with a key that shares it.

## Deutsch

Lässt deinen Assistenten DomusVox über CustosHome nutzen: dieselben Werkzeuge wie der MCP-Server von DomusVox (Räume, Wände, Fenster, Möbel, Geräte, der Sicherungskasten, die Prüfungen des Hauses), aber hinter der Rechte-Matrix, der Bestätigung jedes Vorschlags und dem Protokoll von CustosHome. Eine Verbindung in claude.ai reicht für DomusVox und alle anderen Systeme des Zuhauses.

### Einrichten

1. Öffne in DomusVox **Werkbank → KI-Assistenten** und leg unter **Einer KI Zugang geben** einen Zugang an, zum Beispiel `CustosHome`. Wähle **Lesen** oder **Vorschlagen**, wenn der Assistent auch Änderungen vorschlagen darf. Hake **Sicherungskasten und Stromkreise** nur an, wenn er die Elektrik sehen soll.
2. Kopiere den Schlüssel (`dvxai_…`); DomusVox zeigt ihn nur einmal.
3. Installiere dieses Paket in CustosHome und trag unter **Einstellungen** die Adresse (zum Beispiel `http://192.168.1.40:4173`, ohne `/mcp`) und den Schlüssel ein. Der Schlüssel wird versiegelt gespeichert und nie wieder gezeigt.

### Werkzeuge

Die Werkzeuge kommen von DomusVox und hängen davon ab, was der Schlüssel darf. Sie heißen `domusvox.house.<werkzeug>`, zum Beispiel `domusvox.house.describe_room` oder `domusvox.house.suggest_place`.

- **Lesende** (`list_homes`, `house_overview`, `describe_room`, `search_catalogue`, `house_state`, `check_house`, `list_rules`, `describe_fuse_box`, `list_suggestions`): für eine neue Verbindung offen.
- **Vorschlagende** (`suggest_place`, `suggest_part`, `suggest_circuit`, `suggest_remove`, `discard_suggestion`): sieht eine neue Verbindung nicht. Erlaube sie in der Rechte-Matrix; dann zeigt jeder Aufruf noch eine Vorschau und wartet auf deine Bestätigung. Selbst dann ändert sich am Haus nichts: DomusVox hält den Vorschlag getrennt, bis ein Mensch ihn unter **Werkbank → KI-Assistenten** annimmt.

DomusVox gibt nie die Adresse des Zuhauses, das Hausgedächtnis, Netzwerk- oder Kameraadressen weiter; den Sicherungskasten nur mit einem Schlüssel, der ihn teilt.
