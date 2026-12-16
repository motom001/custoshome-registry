# Network scan

Lets your assistant look at the hosts of your home network: which addresses answer, which ports of a host are open, and what its web page calls itself. Useful to find a device after it got a new address, to see what a NAS offers, or to check that nothing unexpected listens. It knocks and reads; it never signs in or changes anything.

The package sends nothing itself. It asks **CustosHome**, which knocks only on addresses inside the ranges you allow (private ranges only; empty means the networks CustosHome is in), at most 256 addresses and 100 ports a call, 32 at a time, one scan at a time and ten a minute, and logs counts only, never what it saw. The package needs the right `network.scan`, which you confirm when installing it, and CustosHome with the network scan (from December 2026).

Knocking is done over TCP, not ICMP ping: a host that refuses a connection has answered too, but one that drops everything stays unseen. A scan of the home network is visible to its devices; some firewalls note it. Allow the tools for an AI assistant on purpose, under **Rights** in CustosHome.

## Setting up

| Setting        | What                                                                                           |
| -------------- | ---------------------------------------------------------------------------------------------- |
| Allowed ranges | private ranges that may be scanned, e.g. `192.168.1.0/24`; also the default targets of a knock |

## Tools

| Tool                         | What it answers                                                                     |
| ---------------------------- | ----------------------------------------------------------------------------------- |
| `network_scan.hosts.ping`    | which addresses of a range answer a TCP knock, and how (open or refused port, time) |
| `network_scan.ports.check`   | open, closed and silent ports of one host; 42 common ports unless named             |
| `network_scan.http.identify` | status, title, server line and redirect of a web page, HTTP or HTTPS                |
