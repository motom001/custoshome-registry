# Changelog

## 0.2.2

- An answer that says why a tool could not do its job (a refused sign-in, a system that cannot be reached, an input that does not fit) is marked as failed: the assistant sees an error, and the connection test shows it red.

## 0.2.1

- "Allowed ranges" shows under each entry what it covers: the host range from–to, the number of addresses and the normalized range, and says right away when an entry is public or wider than its private block. Needs a CustosHome with @basis-app/packages 0.12 (next image of 17 December 2026 or later).

## 0.2.0

- A service behind a reverse proxy: `address` (in the input) or `name@address` (in the setting "Hosts") connects to the address and sends the name as SNI, so names that resolve to a public address can be checked from inside. Needs a CustosHome that knows `address`; an older one connects to the name as before.
- A refusal names where the allowed ranges come from and the entries of "Allowed ranges" that were not taken, with what was meant (192.168.0.0/16 for 192.168.0.0/8).
- *.home.example in "Hosts" names every host below home.example.

## 0.1.0

- First version. Read only; needs CustosHome with the network checks.
