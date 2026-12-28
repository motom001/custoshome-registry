# Änderungen

## 0.3.2

- Innen baut das Paket auf dem Baukasten der Basis-App auf statt auf eigenen Hilfen. Seine Werkzeuge antworten wie bisher; eine sehr lange Liste, die gekürzt werden muss, zeigt jetzt immer so viele Einträge, wie hineinpassen.

## 0.3.1

- Eine Antwort, die sagt, warum ein Werkzeug seine Aufgabe nicht erledigen konnte (abgelehnte Anmeldung, System nicht erreichbar, unpassende Eingabe), ist als fehlgeschlagen markiert: Der Assistent sieht einen Fehler, und der Verbindungstest zeigt sie rot.

## 0.3.0

- Mehrere Verbindungen: Ein installiertes Paket erreicht mehrere Nginx Proxy Manager, jede mit eigenem Namen, eigener Adresse und eigener Anmeldung, und der Assistent hält sie auseinander (`instances: many`, ADR 0004 von basis-app). Die Verbindung, die du hast, behält ihre Einstellungen.

## 0.2.2

- Jedes Werkzeug hat auch eine deutsche Beschreibung; die deutsche Katalogseite zeigt sie statt der englischen.

## 0.2.1

- Beschreibung und Änderungen gibt es jetzt auch auf Deutsch (`README.de.md`, `CHANGELOG.de.md`); CustosHome zeigt sie, wenn seine Oberfläche deutsch ist.

## 0.2.0

- CustosHome erkennt dieses Paket an seinem Docker-Image und schlägt es auf der Seite „Gefunden“ mit eingetragener Adresse vor.

## 0.1.0

- Erste Version: Hosts, ein Host im Detail, Streams, Zertifikate, Zugriffslisten und ein Überblick über die API von Nginx Proxy Manager. Nur lesend.
