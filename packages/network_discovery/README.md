# Network discovery

Lets your assistant see which devices of your home network announce themselves: over **mDNS** (Bonjour, Avahi: Hue bridges, Chromecasts, printers, Homey, AirPlay, NAS shares …) and over **SSDP** (UPnP: the router, SAT>IP servers, TVs, media players). It also tells CustosHome's page "Found" what it saw, so that CustosHome suggests the packages that fit, with the address filled in. It changes nothing: every tool only reads.

The package sends nothing itself. It asks **CustosHome**, which asks the network from a free port and listens for the answers. CustosHome keeps only answers from private address ranges (the networks it is in, or the ranges you set), reads a device's UPnP description only from the address that answered, runs one search at a time, at most ten a minute, and logs counts only. The package needs the right `network.listen`, which you confirm when installing it, and CustosHome with the network search (from December 2026).

## Host network

Multicast does not leave a Docker bridge network. In the default setup of CustosHome the package hears nothing; it says so. Run CustosHome in the network of the host (`network_mode: host` and `CUSTOSHOME_HOST=127.0.0.1`, see the deploy guide of CustosHome) or in a macvlan network.

## Setting up

| Setting           | What                                                                                  |
| ----------------- | ------------------------------------------------------------------------------------- |
| Seconds to listen | how long a search waits for answers (3)                                               |
| Allowed ranges    | private ranges whose answers are kept, e.g. `192.168.1.0/24`; empty: CustosHome's own |

## Tools

| Tool                                   | What it answers                                                                              |
| -------------------------------------- | -------------------------------------------------------------------------------------------- |
| `network_discovery.mdns.list`          | services by type, each with name, address, port, host name and TXT entries                   |
| `network_discovery.ssdp.list`          | who answers an SSDP search, with search target, name, maker, model and server line           |
| `network_discovery.discovery.findings` | both, in the shape of the page "Found" (`mdns:_hue._tcp`, `ssdp:urn:…`), for the suggestions |
