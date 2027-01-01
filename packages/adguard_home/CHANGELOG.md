# Changelog

## 0.5.1

- `adguard_home.querylog.list` filters blocked, allowed and rewritten queries by their reason, the way AdGuard Home asks for since 0.107.77; its API description no longer names the old filter since 1.0. Older versions are still asked the old way.

## 0.5.0

- `service.items` and `service.sensors` name the address at which you open AdGuard Home in the browser (`address`), so that a program that watches a home can link to it. It is the address of the connection; one that only containers can reach is left out.

## 0.4.0

- New tools `service.items` and `service.sensors`: the state, the reason and the running version of AdGuard Home, its most important numbers, and what helps (`contents/service.yaml`), for programs that watch a home. They need the CustosHome image of the same day or newer.

## 0.3.1

- An answer that says why a tool could not do its job (a refused sign-in, a system that cannot be reached, an input that does not fit) is marked as failed: the assistant sees an error, and the connection test shows it red.

## 0.3.0

- Every tool answers with structured data beside its text (MCP `structuredContent`), taken field by field from the API of AdGuard Home: counts as numbers, times in ISO 8601, durations in milliseconds, each query with client, question, what happened (`action`), the deciding rules with their list, answer, upstream, cache and DNSSEC. A list that does not fit into one answer is cut by whole entries and says so with `truncated` and `total`; a refusal comes as `error` with `code`, `status` and `message`.
- Clients set up by a subnet (such as `192.168.20.0/24`) get their name in the statistics too.
- The overview counts only real own rules, without comments and empty lines.
- `discovery.findings` says why it finds no MAC address: AdGuard Home knows them only from its own DHCP server and from clients set up with one; the router gives them for every device.

## 0.2.3

- New read tool `adguard_home.discovery.findings`: the MAC and IP addresses of DHCP leases and of clients set up with a MAC address, so that CustosHome's page "Found" can hint which package fits a device by the maker of its network card.

## 0.2.2

- Every tool has a German description too; the German catalogue page shows it instead of the English one.

## 0.2.1

- The description and the changes come in German too (`README.de.md`, `CHANGELOG.de.md`); CustosHome shows them when its interface is German.

## 0.2.0

- CustosHome recognises this package by its Docker image and suggests it on the page "Found" with the address filled in.

## 0.1.0

- First version: overview, statistics, query log, domain check, filter lists, clients and DNS rewrites through the local API of AdGuard Home. Read only.
