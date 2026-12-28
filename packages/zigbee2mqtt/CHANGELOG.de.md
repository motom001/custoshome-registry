# Änderungen

## 0.2.5

- Eine Antwort, die sagt, warum ein Werkzeug seine Aufgabe nicht erledigen konnte (abgelehnte Anmeldung, System nicht erreichbar, unpassende Eingabe), ist als fehlgeschlagen markiert: Der Assistent sieht einen Fehler, und der Verbindungstest zeigt sie rot.

## 0.2.4

- Beschreibungen von Werkzeug-Eingaben mit einem Komma werden dort nicht mehr abgeschnitten; der abgeschnittene Teil hatte dem Eingabeschema unbekannte Schlüssel hinzugefügt.

## 0.2.3

- Räume, Geräte und Szenen antworten auch auf `home.rooms.list`, `home.devices.list` und `home.scenes.list` von CustosHome, neben den anderen Smart-Home-Systemen (`contents/home.yaml`).

## 0.2.2

- Jedes Werkzeug hat auch eine deutsche Beschreibung; die deutsche Katalogseite zeigt sie statt der englischen.

## 0.2.1

- Beschreibung und Änderungen gibt es jetzt auch auf Deutsch (`README.de.md`, `CHANGELOG.de.md`); CustosHome zeigt sie, wenn seine Oberfläche deutsch ist.

## 0.2.0

- CustosHome erkennt dieses Paket an seinem Docker-Image und schlägt es auf der Seite „Gefunden“ mit eingetragener Adresse vor.

## 0.1.0

- Erste Version, Stufe 1 der Smart-Home-Werkzeuge: Räume, Geräte, Szenen und Überblick von Zigbee2MQTT, einmal über den WebSocket seines Frontends gelesen. Nur lesend.
