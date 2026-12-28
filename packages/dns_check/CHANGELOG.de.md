# Änderungen

## 0.1.3

- Eine Antwort, die sagt, warum ein Werkzeug seine Aufgabe nicht erledigen konnte (abgelehnte Anmeldung, System nicht erreichbar, unpassende Eingabe), ist als fehlgeschlagen markiert: Der Assistent sieht einen Fehler, und der Verbindungstest zeigt sie rot.

## 0.1.2

- „Erlaubte Bereiche“ zeigt unter jedem Eintrag, was er abdeckt: den Hostbereich von–bis, die Zahl der Adressen und den normalisierten Bereich, und sagt gleich, wenn ein Eintrag öffentlich oder weiter als sein privater Block ist. Braucht ein CustosHome mit @basis-app/packages 0.12 (next-Image vom 17. Dezember 2026 oder später).

## 0.1.1

- tls:// und tcp:// vor einem Server wählen DNS over TLS und TCP. Die Adresse einer Weboberfläche (http://192.168.1.2:8085) wird als ihr Host auf Port 53 gefragt, und die Antwort sagt das.
- Eine Ablehnung nennt, woher die erlaubten Bereiche kommen, und die Einträge, die nicht genommen wurden, mit dem, was gemeint war.

## 0.1.0

- Erste Version. Nur lesend; braucht CustosHome mit den Netzwerkprüfungen.
