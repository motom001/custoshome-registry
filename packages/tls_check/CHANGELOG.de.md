# Änderungen

## 0.2.2

- Eine Antwort, die sagt, warum ein Werkzeug seine Aufgabe nicht erledigen konnte (abgelehnte Anmeldung, System nicht erreichbar, unpassende Eingabe), ist als fehlgeschlagen markiert: Der Assistent sieht einen Fehler, und der Verbindungstest zeigt sie rot.

## 0.2.1

- „Erlaubte Bereiche“ zeigt unter jedem Eintrag, was er abdeckt: den Hostbereich von–bis, die Zahl der Adressen und den normalisierten Bereich, und sagt gleich, wenn ein Eintrag öffentlich oder weiter als sein privater Block ist. Braucht ein CustosHome mit @basis-app/packages 0.12 (next-Image vom 17. Dezember 2026 oder später).

## 0.2.0

- Ein Dienst hinter einem Reverse Proxy: `address` (in der Eingabe) oder `name@adresse` (in der Einstellung „Hosts“) verbindet zur Adresse und sendet den Namen als SNI; so lassen sich Namen, die auf eine öffentliche Adresse zeigen, von innen prüfen. Braucht ein CustosHome, das `address` kennt; ein älteres verbindet wie bisher zum Namen.
- Eine Ablehnung nennt, woher die erlaubten Bereiche kommen, und die Einträge in „Erlaubte Bereiche“, die nicht genommen wurden, mit dem, was gemeint war (192.168.0.0/16 statt 192.168.0.0/8).
- *.home.example in „Hosts“ nennt alle Hosts unter home.example.

## 0.1.0

- Erste Version. Nur lesend; braucht CustosHome mit den Netzwerkprüfungen.
