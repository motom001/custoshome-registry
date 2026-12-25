# Änderungen

## 0.1.3

- Das Schließen und Wiederöffnen von Code-Scanning-Warnungen lässt sich jetzt erlauben: Das Werkzeug ist für KI-Assistenten gesperrt, bis seine eigene Zeile unter Berechtigungen gesetzt ist. Bisher konnte es niemand erlauben, der allein Admin ist.

## 0.1.2

- Der Verbindungstest nennt den einen Grund, warum etwas nicht lesbar ist: im Repository abgeschaltet, noch keine Ergebnisse oder ein fehlendes Recht. Ohne Enddatum sagt er, dass der Token wahrscheinlich nicht abläuft, und wo man nachsieht.
- Die Anleitung sagt, wie du das Schreiben erlaubst: Neue KI-Assistenten lesen zuerst nur.

## 0.1.1

- Am Feld „Erlaubte Repositorys“ steht ein ganzes Beispiel, und dass auch die Adresse eines Repositorys geht.
- Die Anleitung sagt, wann „Verbindung testen“ erscheint: nach dem ersten Speichern.

## 0.1.0

- Erste Version: liest Code-Scanning-Warnungen, Dependabot-Warnungen und Diskussionen der Repositorys aus den Einstellungen; kommentiert, antwortet und bearbeitet eigene Kommentare in Diskussionen nach Vorschau und Bestätigung; schließt und öffnet Code-Scanning-Warnungen, wenn es eingeschaltet ist. Mehrere Verbindungen, jede mit eigenem fein eingestellten Token und eigener Liste, und eine Warnung, bevor ein Token abläuft.
