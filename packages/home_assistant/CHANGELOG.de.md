# Änderungen

## 0.10.0

- `service.sensors` sagt, wann Home Assistant zuletzt automatisch ein Backup von sich gemacht hat (`home_assistant:last_backup`), damit du es vor einem Update siehst. Von Hand gestartete Backups zählen nicht.

## 0.9.1

- Die Energie-Einstellungen passen zu Home Assistant 2027.1, das jede Quelle, jedes Gerät und jede feste Gebühr in drei Listen führt (`sources`, `devices`, `fixed_costs`). `config.read` mit `energy` zeigt jede Einstellung einmal statt in beiden Formen, und `energy_update` ändert die neuen Listen, auch die festen Gebühren. Ältere Versionen von Home Assistant behalten ihre Listen.

## 0.9.0

- `service.sensors` zählt Geräte so wie Home Assistant: `registry_devices` sind die Geräte, die nicht deaktiviert sind, `unreachable_devices` die, bei denen jede aktive Entität nicht verfügbar ist. `devices` und `unreachable` zählen wie bisher Entitäten und heißen jetzt auch so. Eine Grenze, die du dafür eingestellt hast, bleibt; für Geräte stell eine an den neuen Werten ein.
- `service.sensors` nennt die Einträge hinter seinen Zahlen (`affected`), jeden mit dem Weg zu seiner Seite: nicht erreichbare Geräte mit Raum, Integrationen, die nicht laden, mit dem Fehler, wartende Updates mit der neuen Version, offene Reparaturen mit ihrer Schwere. Eine Integration, die wie eine Mailadresse heißt, erscheint mit ihrer Art, und Adressen in einem Fehlertext verlieren Anmeldung und Abfrageteil.

## 0.8.0

- `service.items` und `service.sensors` nennen die Adresse, unter der du Home Assistant im Browser öffnest (`address`), damit ein Programm, das einen Haushalt überwacht, dorthin verlinken kann: die in Home Assistant eingestellte externe Adresse, sonst die interne, sonst die Adresse der Verbindung. Eine Adresse, die nur Container erreichen, fehlt.

## 0.7.0

- Neue Werkzeuge `service.items` und `service.sensors`: Zustand, Grund und laufende Version von Home Assistant, wartende Updates, offene Reparaturen und Integrationen, die nicht laden, und was hilft (`contents/service.yaml`), für Programme, die einen Haushalt überwachen. Nötig ist das CustosHome-Image vom selben Tag oder ein neueres.

## 0.6.1

- Die Schlüssel von Z-Wave-, Zigbee- und Thread-Netzen sind in jeder Antwort ausgeblendet, auch als Liste oder tief verschachtelt, ebenso Listen von Geheimnissen.

## 0.6.0

- Ein ganzes Zuhause über den Assistenten einrichten: `home_assistant.setup.change` legt bis zu 100 Stockwerke, Bereiche, Labels, Kategorien, Helfer, Zonen, Personen, Tags, Dashboards, Ressourcen, Zugangsdaten, Blueprints, Entitäten, Geräte oder Integrationen in einem Aufruf an, ändert oder löscht sie, mit einer Vorschau und einer Bestätigung. Nichts entsteht doppelt, und ein Eintrag, der scheitert, hält die anderen nicht auf.
- `home_assistant.integrations.change` richtet Integrationen ein, auch die Helfer, die Integrationen sind (Template, Gruppe, Verbrauchszähler …), ändert ihre Optionen und nimmt Gefundenes an oder ignoriert es.
- `home_assistant.dashboards.change` schreibt den Inhalt eines Dashboards, ganz oder Ansicht für Ansicht.
- `home_assistant.automations.change` speichert oder löscht mit `items` bis zu 50 Automationen, Skripte und Szenen auf einmal.
- `home_assistant.setup.read` liest das alles. Die neuen Werkzeuge sind für einen KI-Assistenten aus, bis du sie unter Berechtigungen erlaubst; Anlegen, Ändern und Löschen sind getrennt.

## 0.5.2

- Eine Antwort, die sagt, warum ein Werkzeug seine Aufgabe nicht erledigen konnte (abgelehnte Anmeldung, System nicht erreichbar, unpassende Eingabe), ist als fehlgeschlagen markiert: Der Assistent sieht einen Fehler, und der Verbindungstest zeigt sie rot.

## 0.5.1

- Jede Aktion sagt, welche Rechte sie braucht (Anlegen, Lesen, Ändern, Löschen, Ausführen), damit du sie unter Berechtigungen einzeln erlauben kannst: „Ausführen“ zum Schalten eines Lichts, „Anlegen“ für einen neuen Bereich, „Löschen“ zum Löschen einer Automation. `home_assistant.api.change` kann alles und braucht alle außer Lesen. Darf ein KI-Assistent hier schon etwas ändern, bestätigst du das einmal in der Zeile des Werkzeugs.

## 0.5.0

- Mehrere Verbindungen: Ein installiertes Paket erreicht mehrere Home Assistants, jede mit eigenem Namen, eigener Adresse und eigener Anmeldung, und der Assistent hält sie auseinander (`instances: many`, ADR 0004 von basis-app). Die Verbindung, die du hast, behält ihre Einstellungen.

## 0.4.4

- Beschreibungen von Werkzeug-Eingaben mit einem Komma werden dort nicht mehr abgeschnitten; der abgeschnittene Teil hatte dem Eingabeschema unbekannte Schlüssel hinzugefügt.

## 0.4.3

- Räume, Geräte und Szenen antworten auch auf `home.rooms.list`, `home.devices.list` und `home.scenes.list` von CustosHome, neben den anderen Smart-Home-Systemen (`contents/home.yaml`).

## 0.4.2

- `devices.list` und `devices.get` geben die Zeit einer Änderung in UTC mit `Z` an (`2026-12-13T09:15:00Z`), wie es die gemeinsame Sprache `home` 1 verlangt, und null, wenn Home Assistant keine hat.

## 0.4.1

- Jedes Werkzeug hat auch eine deutsche Beschreibung; die deutsche Katalogseite zeigt sie statt der englischen.

## 0.4.0

- Ganz Home Assistant in sieben weiteren Werkzeugen, über seine REST- und WebSocket-API: `config.read` (Entitäten- und Geräteregister, Bereiche, Etagen, Labels, Integrationen, Reparaturen, Systemlog, Add-ons, Energie, Grundeinstellungen), `automations.read` (Automationen, Skripte, Szenen mit Konfiguration, Läufen und Traces), `data.read` (Zustände, Verlauf, Langzeit-Statistiken, Logbuch, Templates, Aktionen), `api.read` (jeder lesende Befehl oder jedes GET).
- Änderungen mit Vorschau von vorher und nachher und deiner Bestätigung: `home.change` (Aktion auslösen, Entitäten und Geräte umbenennen und Bereichen zuordnen, Labels, Bereiche, Etagen und Labels anlegen, Energie, Integration neu laden), `automations.change` (Automationen, Skripte und Szenen anlegen, ändern, löschen, schalten und ausführen), `api.change` (jeder weitere Befehl).
- Geheimnisse erscheinen als (hidden), auch in Automationen und Traces; unverändert zurückgeschickt behalten sie ihren alten Wert.
- Das Durchreichen des MCP-Servers von Home Assistant entfällt: Die Werkzeuge oben decken es mit viel weniger Erlaubnissen ab.
- Braucht ein aktuelles CustosHome, dessen Paket-Runner nach der Anmeldung WebSocket-Nachrichten schickt.

## 0.3.1

- Beschreibung und Änderungen gibt es jetzt auch auf Deutsch (`README.de.md`, `CHANGELOG.de.md`); CustosHome zeigt sie, wenn seine Oberfläche deutsch ist.

## 0.3.0

- CustosHome erkennt dieses Paket an seinem Docker-Image und schlägt es auf der Seite „Gefunden“ mit eingetragener Adresse vor.

## 0.2.0

- Smart-Home-Standardwerkzeuge von CustosHome über die REST-API (Räume, Geräte, Automationen, Szenen, Verlauf, Überblick), Arten und Werte nach Matter wie beim Homey-Paket. Nur lesend. Die Einstellungen sind unter `code` gewandert; ihre Schlüssel bleiben gleich.

## 0.1.0

- Erste Version: reicht die Werkzeuge des MCP-Servers von Home Assistant durch. Lesende Werkzeuge sind für eine neue Verbindung offen; jedes andere Werkzeug fragt bei jedem Aufruf nach Bestätigung.
