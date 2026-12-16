# Netzwerk-Scan

Lässt deinen Assistenten auf die Hosts in deinem Heimnetz schauen: welche Adressen antworten, welche Ports eines Hosts offen sind und wie sich seine Webseite nennt. Hilft, ein Gerät mit neuer Adresse wiederzufinden, zu sehen, was ein NAS anbietet, oder zu prüfen, dass nichts Unerwartetes lauscht. Es klopft an und liest; es meldet sich nirgends an und ändert nichts.

Das Paket sendet selbst nichts. Es fragt **CustosHome**, das nur an Adressen in den Bereichen anklopft, die du erlaubst (nur private Bereiche; leer heißt die Netze, in denen CustosHome ist), höchstens 256 Adressen und 100 Ports je Aufruf, 32 gleichzeitig, immer nur ein Scan zugleich und zehn in der Minute, und das nur Anzahlen protokolliert, nie, was es gesehen hat. Das Paket braucht das Recht `network.scan`, das du beim Installieren bestätigst, und CustosHome mit dem Netzwerk-Scan (ab Dezember 2026).

Angeklopft wird über TCP, nicht per ICMP-Ping: Ein Host, der eine Verbindung ablehnt, hat auch geantwortet, aber einer, der alles verwirft, bleibt unsichtbar. Ein Scan ist für die Geräte im Heimnetz sichtbar; manche Firewalls vermerken ihn. Gib die Werkzeuge einem KI-Assistenten bewusst frei, unter **Berechtigungen** in CustosHome.

## Einrichten

| Einstellung       | Was                                                                                                         |
| ----------------- | ----------------------------------------------------------------------------------------------------------- |
| Erlaubte Bereiche | private Bereiche, die gescannt werden dürfen, z. B. `192.168.1.0/24`; auch die Standardziele beim Anklopfen |

## Werkzeuge

| Werkzeug                     | Was es beantwortet                                                                                            |
| ---------------------------- | ------------------------------------------------------------------------------------------------------------- |
| `network_scan.hosts.ping`    | welche Adressen eines Bereichs auf ein TCP-Anklopfen antworten, und wie (offener oder abgelehnter Port, Zeit) |
| `network_scan.ports.check`   | offene, geschlossene und stille Ports eines Hosts; 42 übliche Ports, wenn keine genannt sind                  |
| `network_scan.http.identify` | Status, Titel, Serverzeile und Weiterleitung einer Webseite, HTTP oder HTTPS                                  |
