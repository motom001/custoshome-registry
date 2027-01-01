# Änderungen

## 0.5.1

- `adguard_home.querylog.list` filtert blockierte, erlaubte und umgeschriebene Anfragen nach ihrem Grund, so wie AdGuard Home es seit 0.107.77 vorsieht; die Beschreibung der API nennt den alten Filter seit 1.0 nicht mehr. Ältere Versionen werden weiter auf dem alten Weg gefragt.

## 0.5.0

- `service.items` und `service.sensors` nennen die Adresse, unter der du AdGuard Home im Browser öffnest (`address`), damit ein Programm, das einen Haushalt überwacht, dorthin verlinken kann. Es ist die Adresse der Verbindung; eine, die nur Container erreichen, fehlt.

## 0.4.0

- Neue Werkzeuge `service.items` und `service.sensors`: Zustand, Grund und laufende Version von AdGuard Home, seine wichtigsten Zahlen und was hilft (`contents/service.yaml`), für Programme, die einen Haushalt überwachen. Nötig ist das CustosHome-Image vom selben Tag oder ein neueres.

## 0.3.1

- Eine Antwort, die sagt, warum ein Werkzeug seine Aufgabe nicht erledigen konnte (abgelehnte Anmeldung, System nicht erreichbar, unpassende Eingabe), ist als fehlgeschlagen markiert: Der Assistent sieht einen Fehler, und der Verbindungstest zeigt sie rot.

## 0.3.0

- Jedes Werkzeug antwortet neben dem Text mit strukturierten Daten (MCP `structuredContent`), Feld für Feld aus der API von AdGuard Home: Zahlen als Zahlen, Zeiten in ISO 8601, Dauern in Millisekunden, jede Anfrage mit Client, Frage, was geschah (`action`), den entscheidenden Regeln mit ihrer Liste, Antwort, Upstream, Cache und DNSSEC. Eine Liste, die nicht in eine Antwort passt, wird nach ganzen Einträgen gekürzt und sagt das mit `truncated` und `total`; eine Ablehnung kommt als `error` mit `code`, `status` und `message`.
- Clients, die über ein Teilnetz eingerichtet sind (etwa `192.168.20.0/24`), bekommen auch in der Statistik ihren Namen.
- Der Überblick zählt nur echte eigene Regeln, ohne Kommentare und leere Zeilen.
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
