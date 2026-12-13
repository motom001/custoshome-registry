# Jellyfin

Lets your assistant read your Jellyfin media server: who is watching what on which device, which libraries there are, whether a film or an album is in the library, what came in last, whether the library scan or another task failed. It changes nothing: every tool only reads.

The package talks to Jellyfin **in the home network**, through its own REST API, with an API key. Nothing goes through a cloud.

## Setting up

1. In Jellyfin, open **Dashboard → API Keys** (under Advanced) and add a key named `CustosHome`.
2. Copy the key.
3. In CustosHome, open the package and set:

| Setting             | What                                                                                                   |
| ------------------- | ------------------------------------------------------------------------------------------------------ |
| Address of Jellyfin | the local address with port, e.g. `http://192.168.1.50:8096`; inside Docker better an IP than `.local` |
| API key             | the key from step 1; CustosHome keeps it sealed, the assistant never sees it                           |

Jellyfin gives every API key the rights of an administrator; it knows no read-only keys. That is why the package itself only ever sends GET requests and has no tool that changes anything. If you remove the key in the dashboard, the package stops at once.

## Tools

| Tool                      | What it answers                                                                            |
| ------------------------- | ------------------------------------------------------------------------------------------ |
| `jellyfin.sessions.list`  | who plays what on which device, how far in, paused, transcoded; how many clients connected |
| `jellyfin.libraries.list` | libraries with type, folders and a running scan                                            |
| `jellyfin.items.search`   | films, series, episodes, albums, songs, artists or books by part of the name (`query`)     |
| `jellyfin.items.latest`   | what came in last, newest first; filter by `kind`                                          |
| `jellyfin.tasks.list`     | scheduled tasks (library scan, metadata …): running, failed last time                      |
| `jellyfin.system.info`    | name, version, update or restart waiting, how many items of each kind, clients playing     |

Starting a library scan or sending a message to a client follow as level 2, each with a preview and a confirmation.

## Deutsch

Lässt deinen Assistenten deinen Jellyfin-Medienserver lesen: wer gerade was auf welchem Gerät schaut, welche Bibliotheken es gibt, ob ein Film oder ein Album in der Bibliothek ist, was zuletzt dazukam, ob der Bibliotheks-Scan oder eine andere Aufgabe fehlgeschlagen ist. Es ändert nichts: Jedes Werkzeug liest nur.

Das Paket spricht mit Jellyfin **im Heimnetz**, über seine eigene REST-API, mit einem API-Schlüssel. Nichts geht über eine Cloud.

**Einrichten:** In Jellyfin unter **Dashboard → API-Schlüssel** (bei Erweitert) einen Schlüssel namens `CustosHome` anlegen und kopieren. In CustosHome beim Paket **Adresse von Jellyfin** (z. B. `http://192.168.1.50:8096`, in Docker besser eine IP-Adresse als `.local`) und **API-Schlüssel** eintragen; CustosHome hält ihn versiegelt, der Assistent sieht ihn nie. Jellyfin gibt jedem API-Schlüssel Administratorrechte, nur lesende Schlüssel kennt es nicht. Deshalb schickt das Paket selbst nur GET-Anfragen und hat kein Werkzeug, das etwas ändert. Wird der Schlüssel im Dashboard gelöscht, hört das Paket sofort auf.

**Werkzeuge:** Was läuft gerade, Bibliotheken auflisten, Bibliothek durchsuchen, Neueste Zugänge, Geplante Aufgaben auflisten, Jellyfin-Überblick. Einen Bibliotheks-Scan starten oder einem Gerät eine Nachricht schicken folgen als Stufe 2, jeweils mit Vorschau und Bestätigung.
