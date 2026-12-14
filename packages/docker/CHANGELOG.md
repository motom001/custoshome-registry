# Changelog

## 0.5.1

- Every tool has a German description too; the German catalogue page shows it instead of the English one.

## 0.5.0

- A container on the host network (`network_mode: host`) lists no ports. `discovery.findings` now names the TCP ports its image exposes, so CustosHome tries the host's address instead of a public domain.

## 0.4.1

- The description and the changes come in German too (`README.de.md`, `CHANGELOG.de.md`); CustosHome shows them when its interface is German.

## 0.4.0

- `discovery.findings` also names, per container, its state, network mode, addresses on Docker networks, unpublished ports and domain-like names (container name, `VIRTUAL_HOST`, Traefik `Host`), so CustosHome finds an address that really answers instead of `127.0.0.1`.
- `containers.inspect` shows the network mode, the address on each network and the port mapping with protocol.

## 0.3.0

- New tool `discovery.findings`: the running containers with image and published ports, so CustosHome's page "Found" suggests the matching packages (Ablago, Nginx Proxy Manager …).

## 0.2.1

- The address is optional: with the Docker socket mounted into CustosHome there is nothing to enter.

## 0.2.0

- New tools: resources of containers (memory, for one container also CPU, network, processes), compose stacks, volumes, networks. Still read only.

## 0.1.0

- First version: list and show containers, read their logs, list images, Docker overview. Read only.
