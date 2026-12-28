# Änderungen

## 0.2.3

- Eine Antwort, die sagt, warum ein Werkzeug seine Aufgabe nicht erledigen konnte (abgelehnte Anmeldung, System nicht erreichbar, unpassende Eingabe), ist als fehlgeschlagen markiert: Der Assistent sieht einen Fehler, und der Verbindungstest zeigt sie rot.

## 0.2.2

- Ein SAT>IP-Server wird an seiner SSDP-Antwort (`urn:ses-com:device:SatIPServer:1`) auf der Seite „Gefunden“ von CustosHome erkannt. Andere SAT>IP-Server antworten genauso; das Paket liest nur den Xoro.

## 0.2.1

- Jedes Werkzeug hat auch eine deutsche Beschreibung; die deutsche Katalogseite zeigt sie statt der englischen.

## 0.2.0

- Die Einstellungen „Benutzername des Proxys“ und „Passwort des Proxys“ sind entfallen: CustosHome erreicht den Xoro unter seiner lokalen Adresse. Dafür gespeicherte Werte werden nicht mehr geschickt und verschwinden beim nächsten Speichern der Einstellungen.

## 0.1.1

- Beschreibung und Änderungen gibt es jetzt auch auf Deutsch (`README.de.md`, `CHANGELOG.de.md`); CustosHome zeigt sie, wenn seine Oberfläche deutsch ist.

## 0.1.0

- Erste Version: Tuner und Überblick eines Xoro SAT>IP Server 8100 über den Status, den seine Weboberfläche lädt. Nur lesend.
