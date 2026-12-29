# Ablago

Lässt deinen Assistenten über CustosHome in [Ablago](https://github.com/motom001/dms) lesen, der Dokumentenablage des Zuhauses: „Wann kann ich den Stromvertrag kündigen?“, „Was ist noch offen?“, „Was steht im Mietvertrag zu Haustieren?“. Ablago hat keinen eigenen MCP-Server, darum liest dieses Paket seine Schnittstelle `/api/v1` mit einem Schlüssel der Stufe **nur lesen**, im Heimnetz, nie über eine Cloud. Es ändert nichts.

## Einrichten

1. Öffne in Ablago **Mein Konto → Schnittstellen → API-Schlüssel** und erzeuge einen Schlüssel, zum Beispiel `CustosHome`, mit dem Recht **nur lesen**. Lass **Passwörter lesen** frei. Am besten für ein Konto, das nur lesen darf, was der Assistent sehen soll: Der Schlüssel sieht nie mehr als sein Konto.
2. Kopiere den Schlüssel (`dms_…`); Ablago zeigt ihn nur einmal.
3. Installiere dieses Paket in CustosHome und trag unter **Einstellungen** die Adresse (zum Beispiel `http://192.168.1.50:8080`, ohne `/api`) und den Schlüssel ein. Der Schlüssel wird versiegelt gespeichert und nie wieder gezeigt.

## Werkzeuge

Alle Werkzeuge lesen nur. Eine neue Verbindung sieht sie; die Rechte-Matrix entscheidet, wer sie nutzen darf.

| Werkzeug                | Was es tut                                                                                                 |
| ----------------------- | ---------------------------------------------------------------------------------------------------------- |
| `ablago.overview.get`   | neue Post, zu erledigende Mappen, überfällige Fristen; nur Zahlen                                          |
| `ablago.folders.search` | sucht in Titeln, Angaben, Notizen und im Volltext der Dokumente, auf Wunsch nur in einem Mappentyp         |
| `ablago.folders.get`    | eine Mappe: Angaben in Worten, Dokumente, Notizen, offene Aufgaben, geplante Erinnerungen, Verweise darauf |
| `ablago.tasks.list`     | offene Aufgaben des Kontos, Fristen und Erinnerungen zuerst nach Datum, Überfälliges markiert              |
| `ablago.inbox.list`     | die Mappen unter „Zu erledigen“ mit dem, was offen ist                                                     |
| `ablago.documents.text` | den Text eines Dokuments, in Stücken zu 20.000 Zeichen                                                     |
| `ablago.types.list`     | die Mappentypen mit ihren Feldern                                                                          |

`ablago.documents.text` mit `compact: true` passt zu Kontoauszügen, deren Text überwiegend aus Leerzeichen besteht. Die Zahl der `|` vor einem Betrag nennt seine Spalte:

```text
Datum  Text  | Ausgaben | Einnahmen | Saldo
24.01  Einkauf  | 5,99 | | 863,52
29.01  Gehalt  | | 150,00 | 1.013,52
```

Passwortfelder verlassen Ablago nie: Das Paket fragt nie danach und lässt sie aus jeder Antwort weg. Den Volltext eines Dokuments bekommt der Assistent, wenn er danach fragt; gib den Schlüssel einem Konto, das nur liest, was der Assistent sehen darf.
