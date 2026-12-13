# Jellyfin

Lässt deinen Assistenten deinen Jellyfin-Medienserver lesen: wer was auf welchem Gerät schaut, welche Bibliotheken es gibt, ob ein Film oder ein Album in der Bibliothek ist, was zuletzt dazukam, ob der Bibliotheks-Scan oder eine andere Aufgabe fehlgeschlagen ist. Es ändert nichts: Jedes Werkzeug liest nur.

Das Paket spricht mit Jellyfin **im Heimnetz**, über seine eigene REST-API, mit einem API-Schlüssel. Nichts geht über eine Cloud.

## Einrichten

1. Öffne in Jellyfin **Dashboard → API-Schlüssel** (unter Erweitert) und leg einen Schlüssel mit dem Namen `CustosHome` an.
2. Kopiere den Schlüssel.
3. Öffne in CustosHome das Paket und trag ein:

| Einstellung          | Was                                                                                                  |
| -------------------- | ---------------------------------------------------------------------------------------------------- |
| Adresse von Jellyfin | die lokale Adresse mit Port, z. B. `http://192.168.1.50:8096`; in Docker besser eine IP als `.local` |
| API-Schlüssel        | der Schlüssel aus Schritt 1; CustosHome hält ihn versiegelt, der Assistent sieht ihn nie             |

Jellyfin gibt jedem API-Schlüssel die Rechte eines Administrators; Schlüssel, die nur lesen, kennt es nicht. Deshalb schickt das Paket selbst nur GET-Anfragen und hat kein Werkzeug, das etwas ändert. Entfernst du den Schlüssel im Dashboard, hört das Paket sofort auf.

## Werkzeuge

| Werkzeug                  | Was es beantwortet                                                                                   |
| ------------------------- | ---------------------------------------------------------------------------------------------------- |
| `jellyfin.sessions.list`  | wer was auf welchem Gerät spielt, wie weit, pausiert, transkodiert; wie viele Clients verbunden sind |
| `jellyfin.libraries.list` | Bibliotheken mit Typ, Ordnern und einem laufenden Scan                                               |
| `jellyfin.items.search`   | Filme, Serien, Folgen, Alben, Lieder, Interpreten oder Bücher nach Namensteil (`query`)              |
| `jellyfin.items.latest`   | was zuletzt dazukam, das Neueste zuerst; Filter nach `kind`                                          |
| `jellyfin.tasks.list`     | geplante Aufgaben (Bibliotheks-Scan, Metadaten …): laufend, beim letzten Mal fehlgeschlagen          |
| `jellyfin.system.info`    | Name, Version, wartendes Update oder Neustart, wie viele Einträge je Art, spielende Clients          |

Einen Bibliotheks-Scan starten oder einem Client eine Nachricht schicken folgen als Stufe 2, jeweils mit Vorschau und Bestätigung.
