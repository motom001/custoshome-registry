# Drucker

Lässt deinen Assistenten die Drucker in deinem Heimnetz lesen: ob ein Drucker bereit ist, druckt oder angehalten hat und warum (kein Papier, Papierstau, eine Klappe offen), wie viel Tinte oder Toner übrig ist und welche Aufträge in der Warteschlange warten. Es ändert nichts: Jedes Werkzeug liest nur.

Das Paket spricht **IPP**, das Internet Printing Protocol, direkt mit dem Drucker im Heimnetz. Fast jeder Netzwerkdrucker der letzten zehn Jahre spricht es (IPP Everywhere, AirPrint, Mopria), ebenso ein Druckserver mit CUPS. Nichts geht über eine Cloud des Herstellers.

## Einrichten

1. Finde die Adresse des Druckers im Heimnetz heraus, zum Beispiel in deinem Router oder auf dem Display des Druckers.
2. Öffne in CustosHome das Paket und trag ein:

| Einstellung              | Was                                                                                                                                                                            |
| ------------------------ | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| Adresse des Druckers     | z. B. `http://192.168.1.40:631/ipp/print`; ohne Pfad nimmt das Paket `/ipp/print`. Eine Warteschlange von CUPS: `http://<cups>:631/printers/<name>`                            |
| Zweiter, dritter Drucker | freiwillig, dasselbe für bis zu zwei weitere Drucker                                                                                                                           |
| Benutzername, Passwort   | nur wenn der Drucker oder CUPS eine Anmeldung verlangt, um die Warteschlange zu zeigen; die meisten brauchen keine. Das Passwort bleibt versiegelt, der Assistent sieht es nie |

Ein Drucker, der nur über `https://` antwortet, zeigt ein eigenes Zertifikat: Bestätige es einmal im Reiter Einstellungen des Pakets.

## Werkzeuge

| Werkzeug                | Was es beantwortet                                                                                             |
| ----------------------- | -------------------------------------------------------------------------------------------------------------- |
| `printer.status.get`    | Modell, Standort, bereit, druckt oder angehalten, die Gründe in Worten, wartende Aufträge, Tinte oder Toner    |
| `printer.supplies.list` | jede Tinte, jeder Toner, jede Trommel und jeder Resttonerbehälter mit Füllstand in Prozent und ob er knapp ist |
| `printer.jobs.list`     | die wartenden Aufträge (bis zu 20 je Drucker), oder mit `completed` die zuletzt fertigen                       |

Jedes Werkzeug nimmt `printer`: die Nummer des Druckers in den Einstellungen (1 bis 3) oder einen Teil seines Namens, Modells oder Standorts. Ohne die Angabe antworten alle Drucker.

Das Paket schickt nur die IPP-Operationen Get-Printer-Attributes und Get-Jobs. Einen Auftrag abbrechen oder anhalten folgt später als Werkzeug, das schreibt, mit Vorschau und Bestätigung.
