# Printers

Lets your assistant read the printers in your home network: whether a printer is idle, printing or stopped and why (out of paper, paper jam, a cover open), how much ink or toner is left, and which jobs wait in the queue. It changes nothing: every tool only reads.

The package speaks **IPP**, the Internet Printing Protocol, directly with the printer in the home network. Almost every network printer of the last ten years speaks it (IPP Everywhere, AirPrint, Mopria), and so does a print server with CUPS. Nothing goes through a cloud of the maker.

## Setting up

1. Find the address of the printer in the home network, for example in your router or on the printer's display.
2. In CustosHome, add one connection per printer (the package has several instances), give it a name such as "Office" and set:

| Setting                | What                                                                                                                                       |
| ---------------------- | ------------------------------------------------------------------------------------------------------------------------------------------ |
| Address of the printer | e.g. `http://192.0.2.40:631/ipp/print`; without a path the package uses `/ipp/print`. A queue of CUPS: `http://<cups>:631/printers/<name>` |
| User name, password    | only if the printer or CUPS asks for a sign-in to show its queue; most need none. The password stays sealed, the assistant never sees it   |

A printer that only answers over `https://` shows a certificate of its own: confirm it once in the settings of that printer.

## Tools

| Tool                    | What it answers                                                                                    |
| ----------------------- | -------------------------------------------------------------------------------------------------- |
| `printer.status.get`    | model, location, idle, printing or stopped, the reasons in plain words, jobs waiting, ink or toner |
| `printer.supplies.list` | each ink, toner, drum or waste supply with its level in percent and whether it is low              |
| `printer.jobs.list`     | the jobs waiting (up to 20), or with `completed` the last finished ones                            |

Each printer is an instance of the package, so each tool takes `instance`, the short name of the printer, as soon as there is more than one; the assistant may be allowed some printers and not others (`printer.@office.status.get`).

The package sends only the IPP operations Get-Printer-Attributes and Get-Jobs. Cancelling or holding a job follows later as a tool that writes, with a preview and a confirmation.

## Deutsch

Lässt deinen Assistenten die Drucker in deinem Heimnetz lesen: ob ein Drucker bereit ist, druckt oder steht und warum (kein Papier, Papierstau, eine Klappe offen), wie viel Tinte oder Toner übrig ist und welche Aufträge warten. Es ändert nichts: Jedes Werkzeug liest nur.

Das Paket spricht **IPP**, das Internet Printing Protocol, direkt mit dem Drucker im Heimnetz. Fast jeder Netzwerkdrucker der letzten zehn Jahre kann es (IPP Everywhere, AirPrint, Mopria), ebenso ein Druckserver mit CUPS. Nichts geht über eine Cloud des Herstellers.

**Einrichten:** Die Adresse des Druckers im Heimnetz suchen, etwa im Router oder am Display des Druckers. In CustosHome für jeden Drucker eine eigene Verbindung anlegen (das Paket hat mehrere Instanzen), ihr einen Namen wie „Büro“ geben und **Adresse des Druckers** eintragen, z. B. `http://192.0.2.40:631/ipp/print` (ohne Pfad nimmt das Paket `/ipp/print`; eine Warteschlange von CUPS: `http://<cups>:631/printers/<name>`). **Benutzername** und **Passwort** nur, wenn Drucker oder CUPS für die Warteschlange eine Anmeldung verlangen; das Passwort bleibt versiegelt, der Assistent sieht es nie. Ein Drucker, der nur über `https://` antwortet, zeigt ein eigenes Zertifikat: einmal in den Einstellungen dieses Druckers bestätigen.

**Werkzeuge:** Druckerzustand anzeigen (Modell, Ort, bereit, druckt oder steht, die Gründe in Worten, wartende Aufträge, Tinte oder Toner), Tinte und Toner auflisten (Füllstand in Prozent, ob knapp), Druckaufträge auflisten (wartende, bis 20, oder mit `completed` die zuletzt fertigen). Jeder Drucker ist eine Instanz des Pakets, deshalb nimmt jedes Werkzeug `instance`, den Kurznamen des Druckers, sobald es mehr als einen gibt; der Assistent kann einzelne Drucker erlaubt bekommen und andere nicht (`printer.@buero.status.get`). Das Paket sendet nur die IPP-Operationen Get-Printer-Attributes und Get-Jobs. Einen Auftrag abbrechen oder anhalten folgt später als schreibendes Werkzeug mit Vorschau und Bestätigung.
