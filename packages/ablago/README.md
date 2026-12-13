# Ablago

Lets your assistant read [Ablago](https://github.com/motom001/dms), the document filing of the home, through CustosHome: "when can I cancel the electricity contract?", "what is still open?", "what does the rental contract say about pets?". Ablago has no MCP server of its own, so this package reads its API `/api/v1` with a key of the level **read only**, in the home network, never through a cloud. It changes nothing.

## Set up

1. In Ablago open **My account → Interfaces → API keys** and create a key, for example `CustosHome`, with the right **read only**. Leave **Read passwords** unticked. Best for an account that may read only what the assistant should see: the key never sees more than its account.
2. Copy the key (`dms_…`); Ablago shows it only once.
3. In CustosHome install this package and enter under **Settings** the address (for example `http://192.168.1.50:8080`, without `/api`) and the key. The key is stored sealed and never shown again.

## Tools

All tools only read. A new connection sees them; the rights matrix decides who may use them.

| Tool                    | What it does                                                                                              |
| ----------------------- | --------------------------------------------------------------------------------------------------------- |
| `ablago.overview.get`   | new post, folders to do, overdue deadlines; numbers only                                                  |
| `ablago.folders.search` | searches titles, fields, notes and the full text of documents, optionally of one folder type              |
| `ablago.folders.get`    | one folder: fields in plain words, documents, notes, open tasks, planned reminders, folders pointing here |
| `ablago.tasks.list`     | open tasks of the key's account, deadlines and reminders first by date, overdue marked                    |
| `ablago.inbox.list`     | the folders under "To do" with what is open                                                               |
| `ablago.documents.text` | the text of one document, in pieces of 20,000 characters                                                  |
| `ablago.types.list`     | the folder types with their fields                                                                        |

Password fields never leave Ablago: the package never asks for them and leaves them out of every answer. The full text of a document does reach the assistant when it asks for it; give the key to an account that reads only what the assistant may see.

## Deutsch

Lässt deinen Assistenten über CustosHome in [Ablago](https://github.com/motom001/dms) lesen, der Dokumentenablage des Zuhauses: „Wann kann ich den Stromvertrag kündigen?“, „Was ist noch offen?“, „Was steht im Mietvertrag zu Haustieren?“. Ablago hat keinen eigenen MCP-Server, darum liest dieses Paket seine Schnittstelle `/api/v1` mit einem Schlüssel der Stufe **nur lesen**, im Heimnetz, nie über eine Cloud. Es ändert nichts.

### Einrichten

1. Öffne in Ablago **Mein Konto → Schnittstellen → API-Schlüssel** und erzeuge einen Schlüssel, zum Beispiel `CustosHome`, mit dem Recht **nur lesen**. Lass **Passwörter lesen** frei. Am besten für ein Konto, das nur lesen darf, was der Assistent sehen soll: Der Schlüssel sieht nie mehr als sein Konto.
2. Kopiere den Schlüssel (`dms_…`); Ablago zeigt ihn nur einmal.
3. Installiere dieses Paket in CustosHome und trag unter **Einstellungen** die Adresse (zum Beispiel `http://192.168.1.50:8080`, ohne `/api`) und den Schlüssel ein. Der Schlüssel wird versiegelt gespeichert und nie wieder gezeigt.

### Werkzeuge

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

Passwortfelder verlassen Ablago nie: Das Paket fragt nie danach und lässt sie aus jeder Antwort weg. Den Volltext eines Dokuments bekommt der Assistent, wenn er danach fragt; gib den Schlüssel einem Konto, das nur liest, was der Assistent sehen darf.
