# Änderungen

## 0.2.0

- Verbinden per Knopfdruck: Adresse eingeben, Knopf auf der Bridge drücken, und CustosHome holt sich den Anwendungsschlüssel selbst. Kein Terminal, keine Anfrage, kein Schlüssel zum Kopieren.
- Das Zertifikat der Bridge wird gegen die Stellen von Philips Hue geprüft; nur eine Bridge ohne deren Unterschrift braucht noch eine Bestätigung.

## 0.1.8

- Eine Antwort, die sagt, warum ein Werkzeug seine Aufgabe nicht erledigen konnte (abgelehnte Anmeldung, System nicht erreichbar, unpassende Eingabe), ist als fehlgeschlagen markiert: Der Assistent sieht einen Fehler, und der Verbindungstest zeigt sie rot.

## 0.1.7

- Die Netzwerkkarte einer Hue Bridge (Hersteller Philips Lighting, `00:17:88`) ist ein Hinweis auf der Seite „Gefunden“ von CustosHome, wenn Omada oder AdGuard Home sie sieht.

## 0.1.6

- Die Hue Bridge wird an ihrer mDNS-Ankündigung (`_hue._tcp`) auf der Seite „Gefunden“ von CustosHome erkannt.

## 0.1.5

- Beschreibungen von Werkzeug-Eingaben mit einem Komma werden dort nicht mehr abgeschnitten; der abgeschnittene Teil hatte dem Eingabeschema unbekannte Schlüssel hinzugefügt.

## 0.1.4

- Räume, Geräte und Szenen antworten auch auf `home.rooms.list`, `home.devices.list` und `home.scenes.list` von CustosHome, neben den anderen Smart-Home-Systemen (`contents/home.yaml`).

## 0.1.3

- `rooms.list` nennt `in` für jeden Raum und jede Zone (null: Hue kennt keine Stockwerke), wie es die gemeinsame Sprache `home` 1 verlangt.

## 0.1.2

- Jedes Werkzeug hat auch eine deutsche Beschreibung; die deutsche Katalogseite zeigt sie statt der englischen.

## 0.1.1

- Beschreibung und Änderungen gibt es jetzt auch auf Deutsch (`README.de.md`, `CHANGELOG.de.md`); CustosHome zeigt sie, wenn seine Oberfläche deutsch ist.

## 0.1.0

- Erste Version, Stufe 1 der Smart-Home-Werkzeuge: Räume und Zonen, Geräte, Automationen, Szenen und Überblick über die lokale CLIP-API v2 der Hue Bridge, per HTTPS mit festgehaltenem Zertifikat. Nur lesend.
