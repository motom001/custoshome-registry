# Änderungen

## 0.3.7

- Die Netzschlüssel von Z-Wave und Zigbee sind in `homey.home.read` ausgeblendet, egal wie tief sie in der Antwort stehen (`networkKeys` und `expandedNetworkKeys` waren bisher zu sehen), ebenso jeder Wert, dessen Name auf key endet. Hat ein KI-Assistent `/api/manager/zwave/state` schon gelesen, lösche diesen Chat.
- Ein Pfad, der eine einzelne geheime Einstellung einer App nennt, zeigt ihren Wert nicht mehr.

## 0.3.6

- Eine Antwort, die sagt, warum ein Werkzeug seine Aufgabe nicht erledigen konnte (abgelehnte Anmeldung, System nicht erreichbar, unpassende Eingabe), ist als fehlgeschlagen markiert: Der Assistent sieht einen Fehler, und der Verbindungstest zeigt sie rot.

## 0.3.5

- Jede Aktion sagt, welche Rechte sie braucht (Anlegen, Lesen, Ändern, Löschen, Ausführen), damit du sie unter Berechtigungen einzeln erlauben kannst: „Ausführen“ zum Schalten eines Geräts, „Ändern“ zum Umbenennen, „Anlegen“ für einen neuen Flow. `homey.api.change` mit POST kann alles und braucht alle außer Lesen. Darf ein KI-Assistent hier schon etwas ändern, bestätigst du das einmal in der Zeile des Werkzeugs.

## 0.3.4

- Der Homey Pro wird an seiner mDNS-Ankündigung (`_homey._tcp`) auf der Seite „Gefunden“ von CustosHome erkannt.

## 0.3.3

- Beschreibungen von Werkzeug-Eingaben mit einem Komma werden dort nicht mehr abgeschnitten; der abgeschnittene Teil hatte das Eingabeschema ungültig gemacht (bei `homey.home.read` bekam der KI-Assistent das Werkzeug gar nicht).

## 0.3.2

- Räume, Geräte und Szenen antworten auch auf `home.rooms.list`, `home.devices.list` und `home.scenes.list` von CustosHome, neben den anderen Smart-Home-Systemen (`contents/home.yaml`).

## 0.3.1

- Jedes Werkzeug hat auch eine deutsche Beschreibung; die deutsche Katalogseite zeigt sie statt der englischen.

## 0.3.0

- Änderungen mit Bestätigung, jedes Werkzeug aus, bis es erlaubt ist, die Vorschau nennt vorher und nachher: `homey.devices.control` (Gerätewert setzen, Flow starten, Stimmung setzen), `homey.home.change` (Gerät umbenennen, in einen anderen Raum verschieben, Variable setzen), `homey.flows.change` (Flow an- oder ausschalten, bearbeiten, anlegen; Karten werden gegen das geprüft, was Homey anbietet) und `homey.api.change` für jede weitere Änderung an Geräten, Flows, Logik, Zonen, Stimmungen und Insights. Sie brauchen die passenden Rechte des API-Schlüssels (README).
- `homey.automations.list` zeigt einen Flow mit jeder Karte, ihren Argumenten und Verzögerungen, und die Ordner.
- `homey.home.read` liest Variablen, Benutzer, jedes Insights-Protokoll, die Flow-Karten, die Homey anbietet, Flow-Ordner, Tags, Apps und jeden GET-Pfad der Web-API.
- `homey.history.get` liest auch jedes Insights-Protokoll (`log`) und Ja/Nein-Werte.
- Ein Name, der auf mehrere Geräte oder Flows passt, wird nicht mehr geraten: die Antwort nennt sie.
- API-Schlüssel, Kennwörter, Tokens und E-Mail-Adressen erscheinen nie.

## 0.2.1

- Beschreibung und Änderungen gibt es jetzt auch auf Deutsch (`README.de.md`, `CHANGELOG.de.md`); CustosHome zeigt sie, wenn seine Oberfläche deutsch ist.

## 0.2.0

- CustosHome erkennt dieses Paket an seinem Docker-Image und schlägt es auf der Seite „Gefunden“ mit eingetragener Adresse vor.

## 0.1.0

- Erste Version, Stufe 1 der Smart-Home-Werkzeuge: Räume, Geräte, Flows, Stimmungen, Verlauf und Überblick über die lokale API von Homey. Nur lesend.
