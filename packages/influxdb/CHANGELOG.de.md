# Änderungen

## 0.3.0

- InfluxDB 1 lässt sich ändern, jedes Mal mit Vorschau: `data.write` schreibt und korrigiert Messwerte und zeigt den alten Wert, `data.delete` löscht Messwerte eines Zeitraums und zählt sie vorher, `setup.change` richtet Datenbanken, Aufbewahrungsregeln und Continuous Queries ein und löscht Measurements. Deine Anmeldung braucht dafür mehr Rechte (siehe Beschreibung); mit einem Nur-Lese-Benutzer bleibt alles, wie es war.
- `data.query` liest aus einer gewählten Aufbewahrungsregel (`retention`), und `buckets.list` zeigt jede Aufbewahrungsregel und Continuous Query von InfluxDB 1.
- CustosHome erkennt den Container `influxdb` auf seiner Seite „Gefunden“.
- Geprüft mit InfluxDB 1.13.2. Fehlt einem Benutzer ein Recht, steht das jetzt da, statt dass das Passwort falsch sei.
- Ein Zeitraum oder `LIMIT` über den Einstellungen ist jetzt auch als fehlgeschlagen markiert.

## 0.2.1

- Eine Antwort, die sagt, warum ein Werkzeug seine Aufgabe nicht erledigen konnte (abgelehnte Anmeldung, System nicht erreichbar, unpassende Eingabe), ist als fehlgeschlagen markiert: Der Assistent sieht einen Fehler, und der Verbindungstest zeigt sie rot.

## 0.2.0

- Mehrere Verbindungen: Ein installiertes Paket erreicht mehrere InfluxDB-Server, jede mit eigenem Namen, eigener Adresse und eigener Anmeldung, und der Assistent hält sie auseinander (`instances: many`, ADR 0004 von basis-app). Die Verbindung, die du hast, behält ihre Einstellungen.

## 0.1.2

- Jedes Werkzeug hat auch eine deutsche Beschreibung; die deutsche Katalogseite zeigt sie statt der englischen.

## 0.1.1

- Beschreibung und Änderungen gibt es jetzt auch auf Deutsch (`README.de.md`, `CHANGELOG.de.md`); CustosHome zeigt sie, wenn seine Oberfläche deutsch ist.

## 0.1.0

- Erste Version: Überblick, Buckets und Datenbanken, Measurements, Felder und Tags, Tag-Werte, Zeitreihen mit Zeitraum, Fenstern und Zeilengrenze, und eine nur lesende InfluxQL-Anweisung, für InfluxDB 1, 2 und 3. Nur lesend.
