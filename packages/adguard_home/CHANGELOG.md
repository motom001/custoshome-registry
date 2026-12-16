# Changelog

## 0.2.4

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
