# Änderungen

## 0.3.2

- Name und Beschreibung sagen, dass dieses Paket das Panel netcup-ccp braucht. Das Paket `netcup` spricht direkt mit netcup.

## 0.3.1

- Eine Antwort, die sagt, warum ein Werkzeug seine Aufgabe nicht erledigen konnte (abgelehnte Anmeldung, System nicht erreichbar, unpassende Eingabe), ist als fehlgeschlagen markiert: Der Assistent sieht einen Fehler, und der Verbindungstest zeigt sie rot.

## 0.3.0

- Mehrere Verbindungen: Ein installiertes Paket erreicht mehrere netcup-Konten, jede mit eigenem Namen, eigener Adresse und eigener Anmeldung, und der Assistent hält sie auseinander (`instances: many`, ADR 0004 von basis-app). Die Verbindung, die du hast, behält ihre Einstellungen.

## 0.2.4

- Beschreibungen von Werkzeug-Eingaben mit einem Komma werden dort nicht mehr abgeschnitten; der abgeschnittene Teil hatte dem Eingabeschema unbekannte Schlüssel hinzugefügt.

## 0.2.3

- Beim Lese-Token steht, dass du es selbst festlegst und wo es hingehört, mit einem Link zur Einrichtung.

## 0.2.2

- Jedes Werkzeug hat auch eine deutsche Beschreibung; die deutsche Katalogseite zeigt sie statt der englischen.

## 0.2.1

- Beschreibung und Änderungen gibt es jetzt auch auf Deutsch (`README.de.md`, `CHANGELOG.de.md`); CustosHome zeigt sie, wenn seine Oberfläche deutsch ist.

## 0.2.0

- CustosHome erkennt dieses Paket an seinem Docker-Image und schlägt es auf der Seite „Gefunden“ mit eingetragener Adresse vor.

## 0.1.0

- Erste Version: Kundenkonten, Domains, DNS-Einträge, wo DNS-Änderungen angekommen sind, Mail-Prüfung, Server, Websites und ein Überblick, gelesen aus deinem eigenen netcup-ccp-Panel mit dessen Lese-Token. Nur lesend.
