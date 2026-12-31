# AdGuard Home

Lässt deinen Assistenten dein AdGuard Home lesen: ob der Schutz an ist, wie viele Anfragen heute geblockt wurden, welches Gerät am meisten fragt, warum eine Seite nicht lädt und welche Regel welcher Liste sie blockt, welche Listen, eigenen Regeln, Clients und DNS-Umschreibungen es gibt. Es ändert nichts: Jedes Werkzeug liest nur, und das Paket schickt nur GET.

Das Paket spricht mit AdGuard Home **im Heimnetz**, über die HTTP-API seiner Weboberfläche (`/control/…`). Nichts geht über eine Cloud.

## Einrichten

1. Wähle einen Benutzer von AdGuard Home für CustosHome. AdGuard Home kennt keine reinen Lese-Benutzer, jeder Benutzer darf über die API Einstellungen ändern; das Paket selbst tut es nie. Wenn du einen eigenen Benutzer nur für CustosHome möchtest, trag ihn unter `users` in `AdGuardHome.yaml` ein (Passwort als bcrypt-Hash) und starte AdGuard Home neu.
2. Öffne in CustosHome das Paket und trag ein:

| Einstellung              | Was                                                                                               |
| ------------------------ | ------------------------------------------------------------------------------------------------- |
| Adresse von AdGuard Home | die Adresse seiner Weboberfläche mit Port, z. B. `http://192.168.1.2:3000` oder `https://dns.lan` |
| Benutzername             | der Benutzer aus Schritt 1; nur leer lassen, wenn AdGuard Home keine Benutzer hat                 |
| Passwort                 | das Passwort dieses Benutzers; CustosHome hält es versiegelt, der Assistent sieht es nie          |

Bei `https` mit selbst signiertem Zertifikat prüfst du dessen Fingerabdruck im Reiter Einstellungen des Pakets und vertraust ihm.

## Werkzeuge

| Werkzeug                          | Was es beantwortet                                                                                                  |
| --------------------------------- | ------------------------------------------------------------------------------------------------------------------- |
| `adguard_home.system.info`        | Version, Schutz an, aus oder pausiert, wo DNS lauscht, seit wann es läuft, Listen und Regeln an                     |
| `adguard_home.stats.get`          | Anfragen und geblockte Anfragen, mittlere Antwortzeit, meistgefragte und geblockte Domains, aktivste Clients        |
| `adguard_home.querylog.list`      | die neuesten Anfragen mit Client, Domain, was passiert ist und der Regel; Filter `search` und `status`              |
| `adguard_home.domains.check`      | ob eine Domain geblockt, erlaubt oder umgeschrieben ist, und durch welche Regel welcher Liste; auf Wunsch je Client |
| `adguard_home.filters.list`       | Block- und Erlaubnislisten mit Regeln und letzter Aktualisierung, eigene Regeln, blockierte Dienste                 |
| `adguard_home.clients.list`       | eingerichtete Clients mit Adressen, Tags und eigenen Einstellungen; Clients, die AdGuard Home nur gesehen hat       |
| `adguard_home.discovery.findings` | MAC- und IP-Adressen der DHCP-Leases und eingerichteten Clients, für die Seite „Gefunden“ von CustosHome            |
| `adguard_home.rewrites.list`      | DNS-Umschreibungen, Domain und Antwort, an oder aus                                                                 |
| `adguard_home.service.items`      | sagt, ob AdGuard Home läuft und schützt, warum nicht, und welche Version läuft                                      |
| `adguard_home.service.sensors`    | nennt die Zahl der DNS-Anfragen, den Anteil der geblockten und die mittlere Antwortzeit als Messwerte               |

Jedes Werkzeug antwortet mit einem kurzen Text und mit strukturierten Daten (`structuredContent` in MCP), die dasselbe und mehr als Felder enthalten: Zahlen, Zeiten in ISO 8601, Dauern in Millisekunden (`_ms`) und zu jeder Anfrage den Client, die Frage, was AdGuard Home tat (`action`: `answered`, `allowed`, `blocked`, `safe_search`, `rewritten`, `error`), die Regeln mit ihrer Liste, die Antwort und den Upstream. Eine Liste, die nicht in eine Antwort passt, wird nach ganzen Einträgen gekürzt, mit `truncated` und `total`. Adressen von Filterlisten kommen ohne Benutzer, Passwort und Query, eigene Upstreams eines Clients nur als Anzahl, denn sie können einen Schlüssel tragen.

Schutz pausieren, eine Domain freigeben oder die Listen aktualisieren folgen später, jeweils mit Vorschau und Bestätigung.
