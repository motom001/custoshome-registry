# Netzwerksuche

Lässt deinen Assistenten sehen, welche Geräte in deinem Heimnetz sich melden: über **mDNS** (Bonjour, Avahi: Hue-Bridges, Chromecasts, Drucker, Homey, AirPlay, NAS-Freigaben …) und über **SSDP** (UPnP: der Router, SAT>IP-Server, Fernseher, Mediaplayer). Außerdem sagt es der Seite „Gefunden“ von CustosHome, was es gesehen hat, damit CustosHome die passenden Pakete vorschlägt, mit eingetragener Adresse. Es ändert nichts: Jedes Werkzeug liest nur.

Das Paket sendet selbst nichts. Es fragt **CustosHome**, das von einem freien Port aus ins Netz fragt und auf die Antworten hört. CustosHome behält nur Antworten aus privaten Adressbereichen (den Netzen, in denen es ist, oder den Bereichen, die du einstellst), liest die UPnP-Beschreibung eines Geräts nur von der Adresse, die geantwortet hat, sucht immer nur einmal gleichzeitig, höchstens zehnmal in der Minute, und protokolliert nur Anzahlen. Das Paket braucht das Recht `network.listen`, das du beim Installieren bestätigst, und CustosHome mit der Netzwerksuche (ab Dezember 2026).

## Netz des Hosts

Multicast verlässt ein Docker-Bridge-Netz nicht. In der Standardeinrichtung von CustosHome hört das Paket nichts; es sagt das dann. Lass CustosHome im Netz des Hosts laufen (`network_mode: host` und `CUSTOSHOME_HOST=127.0.0.1`, siehe die Installationsanleitung von CustosHome) oder in einem macvlan-Netz.

## Einrichten

| Einstellung       | Was                                                                                                 |
| ----------------- | --------------------------------------------------------------------------------------------------- |
| Sekunden zuhören  | wie lange eine Suche auf Antworten wartet (3)                                                       |
| Erlaubte Bereiche | private Bereiche, deren Antworten behalten werden, z. B. `192.168.1.0/24`; leer: die von CustosHome |

## Werkzeuge

| Werkzeug                               | Was es beantwortet                                                                           |
| -------------------------------------- | -------------------------------------------------------------------------------------------- |
| `network_discovery.mdns.list`          | Dienste nach Typ, jeweils mit Name, Adresse, Port, Hostname und TXT-Einträgen                |
| `network_discovery.ssdp.list`          | wer auf eine SSDP-Suche antwortet, mit Suchziel, Name, Hersteller, Modell und Serverzeile    |
| `network_discovery.discovery.findings` | beides in der Form der Seite „Gefunden“ (`mdns:_hue._tcp`, `ssdp:urn:…`), für die Vorschläge |
