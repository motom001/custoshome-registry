# Änderungen

## 0.4.0

- `documents.text` hat eine neue Eingabe `compact`: Der Text kommt ohne die Leerzeichen des Seitenlayouts und ohne Leerzeilen, ein Kontoauszug braucht so deutlich weniger Abfragen. Spalten mit Beträgen (Ausgaben, Einnahmen, Saldo) sind mit `|` getrennt, auch leere. Wo die Spalten nicht eindeutig sind, bleiben die Zeilen ausgerichtet und verlieren nur, was in allen leer ist. Ohne `compact` ändert sich nichts.

## 0.3.1

- Eine Antwort, die sagt, warum ein Werkzeug seine Aufgabe nicht erledigen konnte (abgelehnte Anmeldung, System nicht erreichbar, unpassende Eingabe), ist als fehlgeschlagen markiert: Der Assistent sieht einen Fehler, und der Verbindungstest zeigt sie rot.

## 0.3.0

- Mehrere Verbindungen: Ein installiertes Paket erreicht mehrere Ablagos, jede mit eigenem Namen, eigener Adresse und eigener Anmeldung, und der Assistent hält sie auseinander (`instances: many`, ADR 0004 von basis-app). Die Verbindung, die du hast, behält ihre Einstellungen.

## 0.2.6

- `documents.text` liefert als Text nur den Inhalt des Dokuments, ohne Kopf aus Name und Sprache und ohne den Hinweis, wo es weitergeht; die Sprache ist ein eigenes Feld (`data.language`, `null`, wenn Ablago keine kennt), wo es weitergeht, steht weiter in `data.next`. Ohne Inhalt (noch kein Text, `from` hinter dem Ende) ist der Text leer und der Grund steht in `data.note`.

## 0.2.5

- Beschreibungen von Werkzeug-Eingaben mit einem Komma werden dort nicht mehr abgeschnitten; der abgeschnittene Teil hatte dem Eingabeschema unbekannte Schlüssel hinzugefügt.

## 0.2.4

- Der API-Schlüssel verlinkt direkt auf Mein Konto, Schnittstellen, API-Schlüssel in deinem Ablago.

## 0.2.3

- Jedes Werkzeug hat auch eine deutsche Beschreibung; die deutsche Katalogseite zeigt sie statt der englischen.

## 0.2.2

- Beschreibung und Änderungen gibt es jetzt auch auf Deutsch (`README.de.md`, `CHANGELOG.de.md`); CustosHome zeigt sie, wenn seine Oberfläche deutsch ist.

## 0.2.1

- CustosHome erkennt auf seiner Seite „Gefunden“ auch das Komplett-Image `ghcr.io/motom001/dms-komplett`.

## 0.2.0

- CustosHome erkennt dieses Paket an seinem Docker-Image und schlägt es auf der Seite „Gefunden“ mit eingetragener Adresse vor.

## 0.1.0

- Erste Version: liest Ablago über seine Schnittstelle `/api/v1` mit einem Schlüssel, der nur lesen darf. Sieben Werkzeuge: Überblick, Mappen suchen, eine Mappe anzeigen, offene Aufgaben und Fristen, zu erledigende Mappen, der Text eines Dokuments, Mappentypen. Nie Passwörter.
