# Changelog

## 0.2.0

- A service behind a reverse proxy: `address` (in the input) or `name@address` (in the setting "Hosts") connects to the address and sends the name as SNI, so names that resolve to a public address can be checked from inside. Needs a CustosHome that knows `address`; an older one connects to the name as before.
- A refusal names where the allowed ranges come from and the entries of "Allowed ranges" that were not taken, with what was meant (192.168.0.0/16 for 192.168.0.0/8).
- *.home.example in "Hosts" names every host below home.example.

## 0.1.0

- First version. Read only; needs CustosHome with the network checks.
