# Home Assistant

Lässt deinen Assistenten Home Assistant über CustosHome nutzen: die Smart-Home-Standardwerkzeuge von CustosHome und dieselben Werkzeuge wie der MCP-Server von Home Assistant, aber hinter der Rechte-Matrix, der Bestätigung jeder Änderung und dem Protokoll von CustosHome. Eine Verbindung in claude.ai reicht für Home Assistant und alle anderen Systeme des Zuhauses.

## Einrichten

1. Füge in Home Assistant die Integration **Model Context Protocol Server** hinzu und wähle, welche Werkzeuge sie anbietet (Gerätesteuerung und auf Wunsch Home Assistant selbst).
2. Leg ein langlebiges Zugriffstoken an (Profil, Sicherheit), am besten für einen eigenen Benutzer mit nur den Rechten, die der Assistent braucht.
3. Installiere dieses Paket in CustosHome und trag unter **Einstellungen** die Adresse (zum Beispiel `http://192.168.1.20:8123`) und das Token ein. Das Token wird versiegelt gespeichert und nie wieder gezeigt.

## Standardwerkzeuge

Mit derselben Adresse und demselben Token bringt das Paket auch die Smart-Home-Standardwerkzeuge von CustosHome mit ([docs/smart-home-tools.md](https://github.com/motom001/custoshome/blob/main/docs/smart-home-tools.md)), gelesen über die REST-API von Home Assistant. Sie benennen Gerätearten und Werte nach Matter, genau wie das Homey-Paket, damit eine Frage von beiden Systemen dieselbe Art Antwort bekommt. Sie lesen nur.

| Werkzeug                          | Was es beantwortet                                                                          |
| --------------------------------- | ------------------------------------------------------------------------------------------- |
| `home_assistant.rooms.list`       | Bereiche, die Etage, auf der jeder liegt, wie viele Geräte                                  |
| `home_assistant.devices.list`     | Lampen, Schalter, Thermostate, Rollläden, Schlösser, Sensoren … mit Raum, Art und Hauptwert |
| `home_assistant.devices.get`      | alle Standardwerte eines Geräts, letzte Änderung, erreichbar oder nicht                     |
| `home_assistant.automations.list` | Automationen, an oder aus, letzter Lauf                                                     |
| `home_assistant.scenes.list`      | Szenen und ihre Bereiche                                                                    |
| `home_assistant.history.get`      | wie sich ein Wert über die letzte Stunde, den Tag, die Woche oder den Monat entwickelt hat  |
| `home_assistant.system.info`      | Version, wie viele Geräte nicht erreichbar sind                                             |

Die Bereiche liest das Paket über ein Template (`POST /api/template`), das nur rendert und nichts ändert. Sensoren zählen nur als Geräte, wenn sie eine Geräteklasse haben, die der Standard kennt (Temperatur, Luftfeuchte, CO₂, Leistung, Energie, Batterie, Tür, Fenster, Bewegung …).

## Werkzeuge des MCP-Servers

Die Werkzeuge kommen von Home Assistant und hängen davon ab, was du dort gewählt hast. Sie heißen `home_assistant.<gruppe>.<werkzeug>`, zum Beispiel `home_assistant.homeassistant.get_live_context` oder `home_assistant.intent.hass_turn_on`.

- **Lesende** (Zustand der Geräte, Listen, Verlauf, Traces, Logs, Templates): für eine neue Verbindung offen.
- **Alle anderen** (schalten, Konfiguration ändern): sieht eine neue Verbindung nicht. Erlaube sie in der Rechte-Matrix; dann zeigt jeder Aufruf noch eine Vorschau („Would call intent\_\_HassTurnOn with …“) und wartet auf deine Bestätigung.
