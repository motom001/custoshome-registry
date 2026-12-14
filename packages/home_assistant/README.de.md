# Home Assistant

Lässt deinen Assistenten ganz Home Assistant über CustosHome nutzen, mit 14 Werkzeugen: Geräte, Räume, Register, Integrationen, Reparaturen, Logs, Energie, Add-ons, Verlauf und Statistiken lesen; schalten und einstellen; Entitäten und Geräte umbenennen und Bereichen zuordnen; Automationen, Skripte und Szenen anlegen und bearbeiten. Jede Änderung zeigt eine Vorschau mit vorher und nachher und wartet auf deine Bestätigung, hinter der Rechte-Matrix und dem Protokoll von CustosHome. Eine Verbindung in claude.ai reicht für Home Assistant und alle anderen Systeme des Zuhauses.

## Einrichten

1. Leg in Home Assistant ein langlebiges Zugriffstoken an (Profil, Sicherheit). Register, Integrationen, Reparaturen, Logs, Energie, Add-ons und das Bearbeiten von Automationen brauchen einen Administrator; ein eigener Benutzer für CustosHome hält seine Änderungen im Logbuch auseinander.
2. Installiere dieses Paket in CustosHome und trag unter **Einstellungen** die Adresse (zum Beispiel `http://192.168.1.20:8123`) und das Token ein. Das Token wird versiegelt gespeichert und nie wieder gezeigt.
3. Erlaube in der Rechte-Matrix von CustosHome die Schreibwerkzeuge, die du willst (`home_assistant.home.change`, `home_assistant.automations.change`, `home_assistant.api.change`); für eine neue Verbindung sind sie aus.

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

## Alles Weitere

Das Paket liest die REST-API und die WebSocket-API von Home Assistant (`/api/websocket`), dieselben, die seine eigene Oberfläche nutzt. Vier Werkzeuge lesen, drei ändern.

| Werkzeug                            | Was es tut                                                                                                                                                   |
| ----------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| `home_assistant.config.read`        | Entitäten- und Geräteregister, Bereiche, Etagen und Labels, Integrationen, Reparaturen und wartende Updates, Systemlog, Add-ons, Energie, Grundeinstellungen |
| `home_assistant.automations.read`   | Automationen, Skripte und Szenen; eine mit ihrer ganzen Konfiguration und ihren letzten Läufen; ein Lauf mit seinen Schritten (Trace)                        |
| `home_assistant.data.read`          | Zustände und Attribute jeder Entität, Verlauf, Langzeit-Statistiken, Logbuch, Templates, die vorhandenen Aktionen mit ihren Feldern                          |
| `home_assistant.api.read`           | jeder weitere lesende Befehl der WebSocket-API, jedes GET der REST-API                                                                                       |
| `home_assistant.home.change`        | eine Aktion auslösen, Entitäten und Geräte umbenennen und Bereichen zuordnen, Labels, Bereiche, Etagen und Labels anlegen, Energie, Integration neu laden    |
| `home_assistant.automations.change` | Automationen, Skripte und Szenen anlegen, ändern und löschen; Automationen ein- und ausschalten; sie ausführen                                               |
| `home_assistant.api.change`         | jeder weitere Befehl der WebSocket-API oder POST und DELETE der REST-API                                                                                     |

- **Vorschau:** Jede Änderung sagt zuerst, was passieren würde, mit dem Wert vorher und nachher; bei Automationen, Skripten und Szenen die ganze Konfiguration vorher und nachher oder „neu“. Erst nach deiner Bestätigung ändert das Paket etwas.
- **Geheimnisse** (Tokens, Passwörter, Codes, Webhook-IDs, Bildadressen mit Token) erscheinen als `(hidden)`, auch in Automationen und Traces. Schickt der Assistent eine Konfiguration mit unverändertem `(hidden)` zurück, setzt das Paket den alten Wert wieder ein.
- Automationen, Skripte und Szenen speichert das Paket so wie der Editor von Home Assistant (`/api/config/<art>/config/<id>`), also prüft und lädt Home Assistant sie sofort neu. Was in YAML außerhalb des Editors steht, wird nur gelesen.
- Kamerabilder liest das Paket nie.
- Die WebSocket-API braucht ein CustosHome, dessen Paket-Runner nach der Anmeldung Nachrichten schickt (`net_ws` mit `send`); ein älteres sagt das, statt zu antworten.

Bis 0.3 hat das Paket auch die Werkzeuge des MCP-Servers von Home Assistant durchgereicht. Jedes brauchte eine eigene Erlaubnis, und die Werkzeuge oben decken sie ab; deshalb lässt 0.4 sie weg. Die Integration „Model Context Protocol Server“ in Home Assistant braucht CustosHome nicht mehr.
