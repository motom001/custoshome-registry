# custoshome-registry

Der signierte Paketkatalog von [CustosHome](https://github.com/motom001/custoshome). Jedes Paket verbindet ein System des Zuhauses (Docker, Nginx Proxy Manager, Omada, ein NAS, Home Assistant, Homey …) und bringt seine Werkzeuge mit.

[English](README.md) · **Deutsch**

## So funktioniert es

- Jedes Paket liegt in einem eigenen Ordner, mit Manifest, seinen Texten auf Englisch und Deutsch und seinem Code.
- Ein Workflow prüft jedes Paket, baut den Katalog und signiert ihn. CustosHome installiert nur Pakete aus einem Katalog, dessen Signatur es vertraut.
- Schema, Signatur, Prüfungen und Paket-Läufer kommen aus `@basis-app/packages`, denselben Werkzeugen, die jeder Katalog der Familie nutzt (Ablago, DomusVox, CustosHome). Nur was CustosHome eigen ist, bleibt hier.

## Pakete

| Paket                                           | Was es liest                                                                                                                                                                                  |
| ----------------------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| [docker](packages/docker)                       | Container, ihre Logs, Images, Zustand von Docker, über den gemounteten Socket; löscht ungenutzte Images und aktualisiert Container, sobald du es erlaubst                                     |
| [actual_budget](packages/actual_budget)         | Konten, Buchungen, Budgets, Auswertungen von Actual Budget; trägt ein und ändert, mit Vorschau und Bestätigung                                                                                |
| [adguard_home](packages/adguard_home)           | Zustand, Statistik, Abfrageprotokoll, Filterlisten, Clients, DNS-Umschreibungen; nur lesend über die lokale API                                                                               |
| [adguard_home_sync](packages/adguard_home_sync) | Zustand von Quelle und Replikaten, letzter Abgleich, Log und Zahlen von AdGuard Home Sync; startet einen Abgleich nach deiner Bestätigung                                                     |
| [esphome](packages/esphome)                     | Geräte, Konfigurationen, Live-Protokolle, Firmware-Aufträge von ESPHome; bearbeitet Konfigurationen und installiert Firmware, mit Vorschau und Bestätigung; verbirgt Passwörter und Schlüssel |
| [emqx](packages/emqx)                           | Clients, gespeicherte Nachrichten und wer auf ein Topic hört im MQTT-Broker EMQX; sendet und löscht Nachrichten, mit Vorschau und Bestätigung                                                 |
| [mqtt](packages/mqtt)                           | gespeicherte Nachrichten und Topics eines beliebigen MQTT-Brokers; hört eine Zeit lang mit und sendet Nachrichten, nur auf den Topics, die du je Verbindung freigibst                         |
| [sftp](packages/sftp)                           | Dateien auf einem NAS oder Server über SFTP: listet sie auf, liest sie und lädt sie herunter; legt ab, verschiebt und löscht nach deiner Bestätigung                                          |
| [ftp](packages/ftp)                             | Dateien auf einem NAS oder Server über FTPS oder FTP: listet sie auf, liest sie und lädt sie herunter; legt ab, verschiebt und löscht nach deiner Bestätigung                                 |
| [webdav](packages/webdav)                       | Dateien auf einem NAS oder Server über WebDAV: listet sie auf, liest sie und lädt sie herunter; legt ab, verschiebt und löscht nach deiner Bestätigung                                        |
| [nfs](packages/nfs)                             | Dateien auf einem NAS oder Server über NFS: listet sie auf, liest sie und lädt sie herunter; legt ab, verschiebt und löscht nach deiner Bestätigung                                           |
| [github](packages/github)                       | Code-Scanning-Warnungen, Dependabot-Warnungen, Diskussionen, Security Advisories, Rulesets und Pages der eingetragenen GitHub-Repositorys; schreibt erst nach deiner Bestätigung              |
| [go2rtc](packages/go2rtc)                       | Kamera-Streams von go2rtc, wer zusieht, ob eine Kamera antwortet, das Protokoll; legt Streams an, ändert und entfernt sie, mit Vorschau und Bestätigung                                       |
| [netcup](packages/netcup)                       | Domains und DNS-Einträge bei netcup, auf CloudDNS und den älteren Nameservern; stellt einen einzelnen freigegebenen Eintrag auf eine neue Adresse um                                          |
| [npm](packages/npm)                             | Proxy-Hosts, Weiterleitungen, Streams, Zertifikate, Zugriffslisten von Nginx Proxy Manager; nur lesend                                                                                        |
| [hue](packages/hue)                             | Räume, Zonen, Lampen, Sensoren, Szenen und Automationen einer Philips Hue Bridge; nur lesend über die lokale CLIP-API v2                                                                      |
| [influxdb](packages/influxdb)                   | Buckets und Datenbanken, Measurements, Felder, Tags, Zeitreihen von InfluxDB 1, 2 und 3; schreibt, löscht und richtet InfluxDB 1 ein, mit Vorschau und Bestätigung                            |
| [ugreen](packages/ugreen)                       | Systemzustand, Temperaturen, Speicherpools und Festplatten eines UGREEN-NAS; nur lesend über die lokale API                                                                                   |

## An einem Paket arbeiten

Node 22.18 oder neuer. `npm install`, dann `npm run check`: prüft jedes Paket mit `basis-registry`, baut seinen Code aus dem Quelltext mit dem WASI SDK (in fester Version geholt) und lässt die Paket-Tests gegen ausgedachte Dienste laufen. Die Regeln der Familie: [registry/RULES.de.md](https://github.com/motom001/basis-app/blob/main/registry/RULES.de.md) von basis-app.

Der Katalog wird bei jedem Pull Request geprüft und gebaut. Signiert und veröffentlicht wird er, sobald der Signaturschlüssel eingerichtet ist (Secret `BASIS_REGISTRY_KEY`).

## Upstream beobachten

Jedes Paket spricht mit einer API oder App, die sich ändert, ohne uns zu fragen. [`upstream.yaml`](upstream.yaml) nennt je Paket die offizielle Dokumentation und die Quellen, die beobachtet werden (GitHub-Releases, eine OpenAPI-Spezifikation oder ein API-Changelog, eine Seite mit Release Notes, ein npm-Paket), jede mit dem Stand, gegen den das Paket zuletzt geprüft wurde (`known`). Jeden Sonntag vergleicht der Workflow „Upstream" sie und öffnet je Paket mit einer Änderung ein Issue (Label `upstream`), mit Links und den Zeilen der Release Notes, die von Brüchen, veralteten oder entfernten Dingen sprechen. Paket prüfen, `known` auf den neuen Stand setzen, und der nächste Lauf schließt das Issue. Ein neues Paket braucht einen Eintrag; `npm test` sagt Bescheid. Ein Secret ist nicht nötig.

## Regeln

- Pakete beginnen nur lesend. Ein Werkzeug, das etwas ändert, muss fragen, bevor es handelt.
- Niemals persönliche Daten: keine Adressen, Geräte-IDs, Tokens oder Schlüssel in Paketen, Tests oder Beispielen.
- Wie wir arbeiten: [AGENTS.de.md](AGENTS.de.md).

## Lizenz

[Apache-2.0](LICENSE)
