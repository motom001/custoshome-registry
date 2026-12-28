# Changelog

## 0.1.3

- An answer that says why a tool could not do its job (a refused sign-in, a system that cannot be reached, an input that does not fit) is marked as failed: the assistant sees an error, and the connection test shows it red.

## 0.1.2

- "Allowed ranges" shows under each entry what it covers: the host range from–to, the number of addresses and the normalized range, and says right away when an entry is public or wider than its private block. Needs a CustosHome with @basis-app/packages 0.12 (next image of 17 December 2026 or later).

## 0.1.1

- tls:// and tcp:// in front of a server choose DNS over TLS and TCP. The address of a web page (http://192.168.1.2:8085) is asked as its host on port 53, and the answer says so.
- A refusal names where the allowed ranges come from and the entries that were not taken, with what was meant.

## 0.1.0

- First version. Read only; needs CustosHome with the network checks.
