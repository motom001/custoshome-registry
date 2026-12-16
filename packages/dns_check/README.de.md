# DNS-Prüfung

Lässt deinen Assistenten die DNS-Server in deinem Heimnetz (Pi-hole, AdGuard Home, den Router, Unbound …) fragen, was sie für einen Namen antworten, mehrere Server vergleichen und prüfen, ob die Werbeblockade wirklich wirkt. Es ändert nichts: Jedes Werkzeug liest nur.

Das Paket schickt selbst kein DNS-Paket. Es fragt **CustosHome**, das DNS über UDP, TCP, DNS over TLS und DNS over HTTPS spricht. CustosHome fragt nur Server in privaten Adressbereichen (den Netzen, in denen es ist, oder den Bereichen, die du einstellst) und die Server, die du in den Einstellungen nennst, erlaubt höchstens 60 Abfragen in der Minute und protokolliert jede Prüfung. Das Paket braucht das Recht `network.dns`, das du beim Installieren bestätigst. Es braucht CustosHome mit den Netzwerkprüfungen (ab Dezember 2026).

## Einrichten

| Einstellung       | Was                                                                                                              |
| ----------------- | ---------------------------------------------------------------------------------------------------------------- |
| DNS-Server        | die DNS-Server im Heimnetz, einer je Zeile, der meistgenutzte zuerst, z. B. `192.168.1.2`; auch eine DoH-Adresse |
| Erlaubte Bereiche | private Bereiche, deren Server gefragt werden dürfen, z. B. `192.168.1.0/24`; leer: die Netze von CustosHome     |

## Werkzeuge

| Werkzeug                 | Was es beantwortet                                                                                          |
| ------------------------ | ----------------------------------------------------------------------------------------------------------- |
| `dns_check.dns.query`    | die Antwort eines Servers für Namen und Typ: Antwortcode, Einträge mit TTL, Zeit, DNSSEC geprüft oder nicht |
| `dns_check.dns.compare`  | dieselbe Frage an bis zu zehn Server, und ob sie übereinstimmen                                             |
| `dns_check.adblock.test` | welche von zwölf bekannten Werbe- und Tracking-Domains (oder deiner eigenen Liste) ein Server blockiert     |

Eine Domain gilt als blockiert, wenn der Server sagt, dass es sie nicht gibt (`NXDOMAIN`), sie ablehnt, `0.0.0.0` oder `::` antwortet oder ohne Eintrag antwortet.
