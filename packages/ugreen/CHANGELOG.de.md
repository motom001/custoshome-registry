# Änderungen

## 0.2.2

- Eine Antwort, die sagt, warum ein Werkzeug seine Aufgabe nicht erledigen konnte (abgelehnte Anmeldung, System nicht erreichbar, unpassende Eingabe), ist als fehlgeschlagen markiert: Der Assistent sieht einen Fehler, und der Verbindungstest zeigt sie rot.

## 0.2.1

- Jedes Werkzeug hat auch eine deutsche Beschreibung; die deutsche Katalogseite zeigt sie statt der englischen.

## 0.2.0

- Zustände in Worten statt Codes: System, Temperatur, Lüfter, Speicherpools, Volumes und Platten („normal“, „degraded“, „warning“ …).
- Platten nennen ihren echten Steckplatz (`sata1`, `nvme1`) statt „slot 0“ und zeigen wieder ihre Temperatur; eine schlafende Platte sagt „asleep“.
- `ugreen.storage.list` bringt die SMART-Werte jeder wachen Platte mit: den letzten Test und bei einer NVMe-SSD Abnutzung, verbleibende Lebensdauer und geschriebene Daten in TB. Kein neues Werkzeug, der Assistent fragt also nicht neu nach einer Erlaubnis.

## 0.1.1

- Beschreibung und Änderungen gibt es jetzt auch auf Deutsch (`README.de.md`, `CHANGELOG.de.md`); CustosHome zeigt sie, wenn seine Oberfläche deutsch ist.

## 0.1.0

- Erste Version: NAS-Überblick (System, Temperatur, Lüfter, Last, Speicher) und Speicher (Pools, Volumes, Platten mit Temperatur) über die lokale API von UGOS. Nur lesend.
