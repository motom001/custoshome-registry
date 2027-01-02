# netcup CCP (Panel)

Lässt deinen Assistenten lesen, was dein eigenes [netcup-ccp](https://github.com/motom001/netcup-ccp)-Panel über deine netcup-Kundenkonten weiß: welche Domains du hast, welche DNS-Einträge eine Zone enthält, ob eine DNS-Änderung schon weltweit angekommen ist, ob die Mail-Einstellungen einer Domain stimmen, welche Server laufen und ob deine Websites und ihre Zertifikate in Ordnung sind. Es ändert nichts: Jedes Werkzeug liest nur.

Das Paket spricht nur mit **deinem netcup-ccp-Container im Heimnetz**, mit dessen Lese-Token. Mit netcup selbst spricht es nie: Die API-Schlüssel von netcup und die SCP-Anmeldung bleiben im Panel, und das Panel hält die Anfragegrenze von netcup ein.

Ohne das Panel, oder um einen DNS-Eintrag zu ändern, nimm [netcup](../netcup): Es spricht direkt mit netcup.

## Einrichten

1. Gib netcup-ccp ein Lese-Token: Setz `READ_TOKEN` (oder `READ_TOKEN_FILE`) auf mindestens 24 zufällige Zeichen, zum Beispiel aus `openssl rand -hex 32`, und starte den Container neu. Das Token darf nur Konten, Domains, Zonen, Server, Websites und den Zustand des Containers lesen; Plesk-Anmeldungen, die SCP-Anmeldung und jede Änderung bleiben bei der eigenen Anmeldung des Panels.

   In einer `docker-compose.yml`:

   ```yaml
   services:
     netcup-ccp:
       environment:
         READ_TOKEN: "<das Token>"
   ```

   danach `docker compose up -d netcup-ccp`.

2. Öffne in CustosHome das Paket und trag ein:

| Einstellung        | Was                                                                                       |
| ------------------ | ----------------------------------------------------------------------------------------- |
| Adresse des Panels | die Adresse des netcup-ccp-Containers im Heimnetz, z. B. `http://192.168.1.20:8080`       |
| Lese-Token         | das `READ_TOKEN` aus Schritt 1; CustosHome hält es versiegelt, der Assistent sieht es nie |

## Werkzeuge

| Werkzeug                   | Was es beantwortet                                                                                                               |
| -------------------------- | -------------------------------------------------------------------------------------------------------------------------------- |
| `netcup_ccp.accounts.list` | Kundenkonten mit ID, Kundennummer, welche netcup-APIs sie nutzen, ob ihre Server verbunden sind                                  |
| `netcup_ccp.domains.list`  | die Domains jedes Kontos oder eines Kontos (`account`)                                                                           |
| `netcup_ccp.dns.records`   | die Zone einer Domain (TTL, Serial, DNSSEC, welche API) und ihre Einträge; Filter nach `type` oder `host`                        |
| `netcup_ccp.dns.status`    | wie weit jede Eintragsgruppe ist: in der Warteschlange, bei netcup gespeichert, auf den Nameservern von netcup, weltweit gesehen |
| `netcup_ccp.mail.check`    | MX, SPF, DKIM, DMARC und DNSSEC einer Domain, jeweils mit Urteil und den gefundenen Werten                                       |
| `netcup_ccp.servers.list`  | Server aus dem Server Control Panel von netcup: Zustand, Laufzeit, IP-Adressen, Kerne, Speicher, Platte; Filter nach `query`     |
| `netcup_ccp.sites.list`    | überwachte Websites: Statuscode, Antwortzeit, wie lange das Zertifikat gilt                                                      |
| `netcup_ccp.system.info`   | Version von netcup-ccp, seine Konten, ob seine Anmeldung an ist und ob es seine Daten behält                                     |

Das Konto wird über die Domain gefunden, wenn keines genannt ist. DNS-Einträge ändern oder Server starten und stoppen können als zweiter Schritt folgen, jeweils mit Vorschau und Bestätigung.
