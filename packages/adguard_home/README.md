# AdGuard Home

Lets your assistant read your AdGuard Home: whether protection is on, how many queries were blocked today, which device asks the most, why a site does not load and which rule of which list blocks it, which lists, own rules, clients and DNS rewrites there are. It changes nothing: every tool only reads, and the package only sends GET.

The package talks to AdGuard Home **in the home network**, through the HTTP API of its web interface (`/control/…`). Nothing goes through a cloud.

## Setting up

1. Pick a user of AdGuard Home for CustosHome. AdGuard Home knows no read-only users, so every user may change settings through the API; the package itself never does. If you want a user only for CustosHome, add it under `users` in `AdGuardHome.yaml` (password as a bcrypt hash) and restart AdGuard Home.
2. In CustosHome, open the package and set:

| Setting                 | What                                                                                            |
| ----------------------- | ----------------------------------------------------------------------------------------------- |
| Address of AdGuard Home | the address of its web interface with port, e.g. `http://192.168.1.2:3000` or `https://dns.lan` |
| User name               | the user from step 1; leave empty only if AdGuard Home has no users                             |
| Password                | the password of this user; CustosHome keeps it sealed, the assistant never sees it              |

With `https` and a self-signed certificate, check and trust its fingerprint in the Settings tab of the package.

## Tools

| Tool                         | What it answers                                                                                           |
| ---------------------------- | --------------------------------------------------------------------------------------------------------- |
| `adguard_home.system.info`   | version, protection on, off or paused, where DNS listens, since when it runs, lists and rules on          |
| `adguard_home.stats.get`     | queries and blocked queries, average answer time, most asked and blocked domains, most active clients     |
| `adguard_home.querylog.list` | the newest queries with client, domain, what happened and the rule; filter by `search` and `status`       |
| `adguard_home.domains.check` | whether a domain is blocked, allowed or rewritten, and by which rule of which list; optionally per client |
| `adguard_home.filters.list`  | blocklists and allowlists with rules and last update, own rules, blocked services                         |
| `adguard_home.clients.list`  | clients set up with addresses, tags and own settings; clients AdGuard Home only saw                       |
| `adguard_home.rewrites.list` | DNS rewrites, domain and answer, on or off                                                                |

Pausing protection, unblocking a domain or refreshing the lists follow later, each with a preview and a confirmation.

## Deutsch

Lässt deinen Assistenten dein AdGuard Home lesen: ob der Schutz an ist, wie viele Anfragen heute geblockt wurden, welches Gerät am meisten fragt, warum eine Seite nicht lädt und welche Regel welcher Liste sie blockt, welche Listen, eigenen Regeln, Clients und DNS-Umschreibungen es gibt. Es ändert nichts: Jedes Werkzeug liest nur, das Paket schickt nur GET.

Das Paket spricht mit AdGuard Home **im Heimnetz**, über die HTTP-API seiner Weboberfläche (`/control/…`). Nichts geht über eine Cloud.

**Einrichten:** Einen Benutzer von AdGuard Home für CustosHome wählen. AdGuard Home kennt keine reinen Lese-Benutzer, jeder Benutzer darf über die API Einstellungen ändern; das Paket selbst tut es nie. Wer einen eigenen Benutzer für CustosHome möchte, trägt ihn unter `users` in `AdGuardHome.yaml` ein (Passwort als bcrypt-Hash) und startet AdGuard Home neu. In CustosHome beim Paket **Adresse von AdGuard Home** (Weboberfläche mit Port, z. B. `http://192.168.1.2:3000`), **Benutzername** und **Passwort** eintragen; CustosHome hält das Passwort versiegelt, der Assistent sieht es nie. Bei `https` mit selbst signiertem Zertifikat dessen Fingerabdruck im Reiter Einstellungen prüfen und vertrauen.

**Werkzeuge:** AdGuard-Home-Überblick, Statistik lesen, Abfrageprotokoll lesen (Filter Suche und Status), Domain prüfen (welche Regel welcher Liste entscheidet, auf Wunsch je Client), Filterlisten und Regeln auflisten, Clients auflisten, DNS-Umschreibungen auflisten. Schutz pausieren, eine Domain freigeben oder Listen aktualisieren folgen später, jeweils mit Vorschau und Bestätigung.
