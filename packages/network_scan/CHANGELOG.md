# Changelog

## 0.1.3

- hosts.ping without targets works with large allowed ranges: CustosHome knocks on at most 256 addresses a call, so the package takes the ranges that fit whole and the start of the larger ones (192.168.0.0/16: 192.168.0.1 to 192.168.0.255) and says which addresses it left out. Before, "Test connection" and every call without targets failed with "at most 256".
- A refusal, a failed scan or a missing input carries `"failed": true`, so "Test connection" shows it red instead of "The connection works" (with @basis-app/packages that knows it, motom001/basis-app#399).
- The help of "Allowed ranges" fits the 300 characters the app shows and says what hosts.ping does without targets.

## 0.1.2

- "Allowed ranges" shows under each entry what it covers: the host range from–to, the number of addresses and the normalized range, and says right away when an entry is public or wider than its private block. Needs a CustosHome with @basis-app/packages 0.12 (next image of 17 December 2026 or later).

## 0.1.1

- A refusal names where the allowed ranges come from and the entries of "Allowed ranges" that were not taken, with what was meant (192.168.0.0/16 for 192.168.0.0/8). An empty setting uses the ranges another network package names.

## 0.1.0

- First version. Read only; needs CustosHome with the network scan.
