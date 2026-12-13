# netcup CCP

Lets your assistant read what your own [netcup-ccp](https://github.com/motom001/netcup-ccp) panel knows about your netcup customer accounts: which domains you have, which DNS records a zone holds, whether a DNS change has already arrived worldwide, whether the mail settings of a domain are sound, which servers run, and whether your websites and their certificates are fine. It changes nothing: every tool only reads.

The package talks only to **your netcup-ccp container in the home network**, with its read token. It never talks to netcup itself: netcup's API keys and the SCP sign-in stay in the panel, and the panel keeps netcup's request limit.

## Setting up

1. Give netcup-ccp a read token: set `READ_TOKEN` (or `READ_TOKEN_FILE`) to at least 24 random characters, for example from `openssl rand -hex 32`, and restart the container. The token may only read accounts, domains, zones, servers, websites and the container's state; Plesk logins, the SCP sign-in and every change stay with the panel's own sign-in.
2. In CustosHome, open the package and set:

| Setting              | What                                                                                         |
| -------------------- | -------------------------------------------------------------------------------------------- |
| Address of the panel | the address of the netcup-ccp container in the home network, e.g. `http://192.168.1.20:8080` |
| Read token           | the `READ_TOKEN` from step 1; CustosHome keeps it sealed, the assistant never sees it        |

## Tools

| Tool                       | What it answers                                                                                                 |
| -------------------------- | --------------------------------------------------------------------------------------------------------------- |
| `netcup_ccp.accounts.list` | customer accounts with id, customer number, which netcup APIs they use, whether their servers are connected     |
| `netcup_ccp.domains.list`  | the domains of every account, or of one (`account`)                                                             |
| `netcup_ccp.dns.records`   | the zone of a domain (TTL, serial, DNSSEC, which API) and its records; filter by `type` or `host`               |
| `netcup_ccp.dns.status`    | how far each record set has got: queued, saved at netcup, on netcup's name servers, seen worldwide              |
| `netcup_ccp.mail.check`    | MX, SPF, DKIM, DMARC and DNSSEC of a domain, each with a verdict and the values found                           |
| `netcup_ccp.servers.list`  | servers from netcup's Server Control Panel: state, uptime, IP addresses, cores, memory, disk; filter by `query` |
| `netcup_ccp.sites.list`    | watched websites: status code, response time, how long the certificate is valid                                 |
| `netcup_ccp.system.info`   | version of netcup-ccp, its accounts, whether its sign-in is on and whether it keeps its data                    |

The account is found by the domain unless one is named. Changing DNS records or starting and stopping servers may follow as a second step, each with a preview and a confirmation.

## Deutsch

Lässt deinen Assistenten lesen, was dein eigenes [netcup-ccp](https://github.com/motom001/netcup-ccp)-Panel über deine netcup-Kundenkonten weiß: welche Domains du hast, welche DNS-Einträge eine Zone hat, ob eine DNS-Änderung schon weltweit angekommen ist, ob die Mail-Einstellungen einer Domain stimmen, welche Server laufen und ob deine Websites und ihre Zertifikate in Ordnung sind. Es ändert nichts: Jedes Werkzeug liest nur.

Das Paket spricht nur mit **deinem netcup-ccp-Container im Heimnetz**, mit dessen Lese-Token. Mit netcup selbst spricht es nie: Die API-Schlüssel von netcup und die SCP-Anmeldung bleiben im Panel, und das Panel hält das Anfragelimit von netcup ein.

**Einrichten:** In netcup-ccp `READ_TOKEN` (oder `READ_TOKEN_FILE`) auf mindestens 24 zufällige Zeichen setzen, etwa aus `openssl rand -hex 32`, und den Container neu starten. Das Token darf nur Konten, Domains, Zonen, Server, Websites und den Zustand des Containers lesen; Plesk-Anmeldungen, die SCP-Anmeldung und jede Änderung bleiben der Anmeldung im Panel vorbehalten. In CustosHome beim Paket **Adresse des Panels** (z. B. `http://192.168.1.20:8080`) und **Lese-Token** eintragen; CustosHome hält es versiegelt, der Assistent sieht es nie.

**Werkzeuge:** Kundenkonten auflisten, Domains auflisten, DNS-Einträge anzeigen (Filter Typ, Host), prüfen, wo DNS-Änderungen angekommen sind, Mail-Einstellungen prüfen, Server auflisten, Websites und Zertifikate prüfen, Panel-Überblick. Das Konto wird über die Domain gefunden, wenn keins genannt ist. DNS-Einträge ändern oder Server starten und stoppen können als zweiter Schritt folgen, jeweils mit Vorschau und Bestätigung.
