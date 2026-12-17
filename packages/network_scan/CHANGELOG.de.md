# Änderungen

## 0.1.3

- hosts.ping ohne Ziele klappt mit großen erlaubten Bereichen: CustosHome klopft je Aufruf an höchstens 256 Adressen, also nimmt das Paket die Bereiche, die ganz passen, und den Anfang der größeren (192.168.0.0/16: 192.168.0.1 bis 192.168.0.255) und sagt, welche Adressen es ausgelassen hat. Vorher scheiterten „Verbindung testen“ und jeder Aufruf ohne Ziele mit „at most 256“.
- Eine Ablehnung, ein gescheiterter Scan oder eine fehlende Eingabe trägt `"failed": true`, so zeigt „Verbindung testen“ sie rot statt „Die Verbindung steht“ (mit einem @basis-app/packages, das es kennt, motom001/basis-app#399).
- Die Hilfe zu „Erlaubte Bereiche“ passt in die 300 Zeichen, die die App zeigt, und sagt, was hosts.ping ohne Ziele tut.

## 0.1.2

- „Erlaubte Bereiche“ zeigt unter jedem Eintrag, was er abdeckt: den Hostbereich von–bis, die Zahl der Adressen und den normalisierten Bereich, und sagt gleich, wenn ein Eintrag öffentlich oder weiter als sein privater Block ist. Braucht ein CustosHome mit @basis-app/packages 0.12 (next-Image vom 17. Dezember 2026 oder später).

## 0.1.1

- Eine Ablehnung nennt, woher die erlaubten Bereiche kommen, und die Einträge in „Erlaubte Bereiche“, die nicht genommen wurden, mit dem, was gemeint war (192.168.0.0/16 statt 192.168.0.0/8). Eine leere Einstellung nimmt die Bereiche, die ein anderes Netzwerkpaket nennt.

## 0.1.0

- Erste Version. Nur lesend; braucht CustosHome mit dem Netzwerk-Scan.
