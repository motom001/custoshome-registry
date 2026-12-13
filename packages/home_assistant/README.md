# Home Assistant

Lets your assistant use Home Assistant through CustosHome: the same tools as Home Assistant's own MCP server, but behind the rights matrix, the confirmation of every change and the log of CustosHome. One connection in claude.ai is enough for Home Assistant and every other system of the home.

## Set up

1. In Home Assistant add the integration **Model Context Protocol Server** and choose which tools it offers (Device control, and Home Assistant itself if you like).
2. Create a long-lived access token (profile, Security), best for an own user with only the rights the assistant needs.
3. In CustosHome install this package and enter under **Settings** the address (for example `http://192.168.1.20:8123`) and the token. The token is stored sealed and never shown again.

## Tools

The tools come from Home Assistant and depend on what you chose there. They appear as `home_assistant.<group>.<tool>`, for example `home_assistant.homeassistant.get_live_context` or `home_assistant.intent.hass_turn_on`.

- **Reading** (state of devices, lists, history, traces, logs, templates): open to a new connection.
- **Everything else** (switching, changing the configuration): a new connection does not see them. Allow them in the rights matrix; then each call still shows a preview ("Would call intent\_\_HassTurnOn with …") and waits for your confirmation.

## Deutsch

Lässt deinen Assistenten Home Assistant über CustosHome nutzen: dieselben Werkzeuge wie der MCP-Server von Home Assistant, aber hinter der Rechte-Matrix, der Bestätigung jeder Änderung und dem Protokoll von CustosHome. Eine Verbindung in claude.ai reicht für Home Assistant und alle anderen Systeme des Zuhauses.

### Einrichten

1. Füge in Home Assistant die Integration **Model Context Protocol Server** hinzu und wähle, welche Werkzeuge sie anbietet (Gerätesteuerung und auf Wunsch Home Assistant selbst).
2. Leg ein langlebiges Zugriffstoken an (Profil, Sicherheit), am besten für einen eigenen Benutzer mit nur den Rechten, die der Assistent braucht.
3. Installiere dieses Paket in CustosHome und trag unter **Einstellungen** die Adresse (zum Beispiel `http://192.168.1.20:8123`) und das Token ein. Das Token wird versiegelt gespeichert und nie wieder gezeigt.

### Werkzeuge

Die Werkzeuge kommen von Home Assistant und hängen davon ab, was du dort gewählt hast. Sie heißen `home_assistant.<gruppe>.<werkzeug>`, zum Beispiel `home_assistant.homeassistant.get_live_context` oder `home_assistant.intent.hass_turn_on`.

- **Lesende** (Zustand der Geräte, Listen, Verlauf, Traces, Logs, Templates): für eine neue Verbindung offen.
- **Alle anderen** (schalten, Konfiguration ändern): sieht eine neue Verbindung nicht. Erlaube sie in der Rechte-Matrix; dann zeigt jeder Aufruf noch eine Vorschau („Would call intent\_\_HassTurnOn with …“) und wartet auf deine Bestätigung.
