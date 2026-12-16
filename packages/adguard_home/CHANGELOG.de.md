# Änderungen

## 0.2.4

- `discovery.findings` sagt, warum es keine MAC-Adresse findet: AdGuard Home kennt sie nur von seinem eigenen DHCP-Server und von Clients, die mit einer eingerichtet sind; der Router liefert sie für jedes Gerät.

## 0.2.3

- Neues Lesewerkzeug `adguard_home.discovery.findings`: MAC- und IP-Adressen der DHCP-Leases und der mit MAC-Adresse eingerichteten Clients, damit die Seite „Gefunden“ von CustosHome am Hersteller der Netzwerkkarte erkennen kann, welches Paket zu einem Gerät passen könnte.

## 0.2.2

- Jedes Werkzeug hat auch eine deutsche Beschreibung; die deutsche Katalogseite zeigt sie statt der englischen.

## 0.2.1

- Beschreibung und Änderungen gibt es jetzt auch auf Deutsch (`README.de.md`, `CHANGELOG.de.md`); CustosHome zeigt sie, wenn seine Oberfläche deutsch ist.

## 0.2.0

- CustosHome erkennt dieses Paket an seinem Docker-Image und schlägt es auf der Seite „Gefunden“ mit eingetragener Adresse vor.

## 0.1.0

- Erste Version: Überblick, Statistik, Abfrageprotokoll, Domain-Prüfung, Filterlisten, Clients und DNS-Umschreibungen über die lokale API von AdGuard Home. Nur lesend.
