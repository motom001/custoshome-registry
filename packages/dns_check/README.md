# DNS check

Lets your assistant ask the DNS servers of your home network (Pi-hole, AdGuard Home, the router, Unbound …) what they answer for a name, compare several servers and test whether ad blocking really works. It changes nothing: every tool only reads.

The package sends no DNS packet itself. It asks **CustosHome**, which speaks DNS over UDP, TCP, DNS over TLS and DNS over HTTPS. CustosHome asks only servers in private address ranges (the networks it is in, or the ranges you set) and the servers you name in the settings, allows at most 60 lookups a minute and logs every check. The package needs the right `network.dns`, which you confirm when installing it. It needs CustosHome with the network checks (from December 2026).

## Setting up

| Setting        | What                                                                                                          |
| -------------- | ------------------------------------------------------------------------------------------------------------- |
| DNS servers    | the DNS servers of the home network, one per line, the most used first, e.g. `192.168.1.2`; a DoH address too |
| Allowed ranges | private ranges whose servers may be asked, e.g. `192.168.1.0/24`; empty: the networks CustosHome is in        |

## Tools

| Tool                     | What it answers                                                                                     |
| ------------------------ | --------------------------------------------------------------------------------------------------- |
| `dns_check.dns.query`    | one server's answer for a name and type: answer code, records with TTL, time, DNSSEC checked or not |
| `dns_check.dns.compare`  | the same question to up to ten servers, and whether they agree                                      |
| `dns_check.adblock.test` | which of twelve well-known ad and tracking domains (or your own list) a server blocks               |

A domain counts as blocked when the server says it does not exist (`NXDOMAIN`), refuses it, answers `0.0.0.0` or `::`, or answers with no record.
