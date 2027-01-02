# custoshome-registry

The signed package catalogue of [CustosHome](https://github.com/motom001/custoshome). Each package connects one system of a home (Docker, Nginx Proxy Manager, Omada, a NAS, Home Assistant, Homey …) and brings its tools.

**English** · [Deutsch](README.de.md)

## How it works

- Each package lives in its own folder, with a manifest, its texts in English and German, and its code.
- A workflow checks every package, builds the catalogue and signs it. CustosHome installs only packages from a catalogue whose signature it trusts.
- Schema, signature, checks and runner come from `@basis-app/packages`, the same tools every registry of the family uses (Ablago, DomusVox, CustosHome). Only what is special to CustosHome stays here.

## Packages

| Package                                         | What it reads                                                                                                                                                          |
| ----------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| [docker](packages/docker)                       | containers, their logs, images, Docker's state, through the mounted socket; removes unused images and updates containers once you allow it                             |
| [actual_budget](packages/actual_budget)         | accounts, transactions, budgets, reports of Actual Budget; adds and changes them, with preview and confirmation                                                        |
| [adguard_home](packages/adguard_home)           | state, statistics, query log, filter lists, clients, DNS rewrites; read-only through the local API                                                                     |
| [adguard_home_sync](packages/adguard_home_sync) | state of origin and replicas, last sync, log and numbers of AdGuard Home Sync; starts a sync after your confirmation                                                   |
| [esphome](packages/esphome)                     | devices, configurations, live logs, firmware jobs of ESPHome; edits configurations and installs firmware, with preview and confirmation; hides passwords and keys      |
| [emqx](packages/emqx)                           | clients, retained messages and who listens to a topic in the MQTT broker EMQX; sends and deletes messages, with preview and confirmation                               |
| [mqtt](packages/mqtt)                           | retained messages and topics of any MQTT broker; listens for a while and sends messages, only on the topics you allow for each connection                              |
| [sftp](packages/sftp)                           | files on a NAS or server over SFTP: lists, reads and downloads them; stores, moves and deletes after your confirmation                                                 |
| [ftp](packages/ftp)                             | files on a NAS or server over FTPS or FTP: lists, reads and downloads them; stores, moves and deletes after your confirmation                                          |
| [webdav](packages/webdav)                       | files on a NAS or server over WebDAV: lists, reads and downloads them; stores, moves and deletes after your confirmation                                               |
| [nfs](packages/nfs)                             | files on a NAS or server over NFS: lists, reads and downloads them; stores, moves and deletes after your confirmation                                                  |
| [github](packages/github)                       | code scanning alerts, Dependabot alerts, discussions, security advisories, rulesets and Pages of the GitHub repositories you list; writes only after your confirmation |
| [go2rtc](packages/go2rtc)                       | camera streams of go2rtc, who watches, whether a camera answers, the log; adds, changes and removes streams, with preview and confirmation                             |
| [netcup](packages/netcup)                       | domains and DNS records at netcup, on CloudDNS and the older name servers; points a single record you allowed to a new address                                         |
| [npm](packages/npm)                             | proxy hosts, redirections, streams, certificates, access lists of Nginx Proxy Manager; read-only                                                                       |
| [hue](packages/hue)                             | rooms, zones, lights, sensors, scenes and automations of a Philips Hue Bridge; read-only through the local CLIP API v2                                                 |
| [influxdb](packages/influxdb)                   | buckets and databases, measurements, fields, tags, time series of InfluxDB 1, 2 and 3; writes, deletes and sets up InfluxDB 1, with preview and confirmation           |
| [ugreen](packages/ugreen)                       | system state, temperatures, storage pools and disks of a UGREEN NAS; read-only through the local API                                                                   |

## Working on a package

Node 22.18 or newer. `npm install`, then `npm run check`: checks every package with `basis-registry`, builds its code from source with the WASI SDK (fetched in a fixed version) and runs the package tests against made-up services. The rules of the family: [registry/RULES.md](https://github.com/motom001/basis-app/blob/main/registry/RULES.md) of basis-app.

The catalogue is checked and built on every pull request. It is signed and published once the signing key is set up (secret `BASIS_REGISTRY_KEY`).

## Watching the upstream

Every package talks to an API or app that changes without asking us. [`upstream.yaml`](upstream.yaml) names, per package, the official docs and the sources to watch (GitHub releases, an OpenAPI spec or API changelog, a release notes page, an npm package), each with the state the package was last checked against (`known`). Every Sunday the workflow "Upstream" compares them and opens one issue per package with a change (label `upstream`), with links and the lines of the release notes that speak of breaking, deprecated or removed things. Check the package, set `known` to the new state, and the next run closes the issue. A new package needs an entry; `npm test` says so. No secret is needed.

## Rules

- Packages start read-only. A tool that changes something must ask before it acts.
- No personal data, ever: no addresses, device IDs, tokens or keys in packages, tests or examples.
- How we work: [AGENTS.md](AGENTS.md).

## Licence

[Apache-2.0](LICENSE)
