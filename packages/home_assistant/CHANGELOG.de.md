# Änderungen

## 0.3.1

- Beschreibung und Änderungen gibt es jetzt auch auf Deutsch (`README.de.md`, `CHANGELOG.de.md`); CustosHome zeigt sie, wenn seine Oberfläche deutsch ist.

## 0.3.0

- CustosHome erkennt dieses Paket an seinem Docker-Image und schlägt es auf der Seite „Gefunden“ mit eingetragener Adresse vor.

## 0.2.0

- Smart-Home-Standardwerkzeuge von CustosHome über die REST-API (Räume, Geräte, Automationen, Szenen, Verlauf, Überblick), Arten und Werte nach Matter wie beim Homey-Paket. Nur lesend. Die Einstellungen sind unter `code` gewandert; ihre Schlüssel bleiben gleich.

## 0.1.0

- Erste Version: reicht die Werkzeuge des MCP-Servers von Home Assistant durch. Lesende Werkzeuge sind für eine neue Verbindung offen; jedes andere Werkzeug fragt bei jedem Aufruf nach Bestätigung.
