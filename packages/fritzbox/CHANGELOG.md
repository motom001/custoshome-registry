# Changelog

## 0.4.0

- `overview` gives the public addresses as data too (`internet`: `connected`, `ipv4`, `ipv6`), so that a script can read them without searching the text, for example to keep a DNS record up to date. Without a connection they are `null`.

## 0.3.0

- `service.items`, `service.sensors`, `service.wifi` and `service.phones` name the address at which you open the FRITZ!Box in the browser (`address`), so that a program that watches a home can link to it: `http://` and the IP address or `fritz.box` of the connection. With any other name it is left out.

## 0.2.0

- New tools `service.items` and `service.sensors`: the state and the reason of the box, the internet and the telephony, FRITZ!OS, speed and quality of the line, and what helps (`contents/service.yaml`), for programs that watch a home. They need the CustosHome image of the same day or newer.
- New tools `service.wifi` (devices of each Wi-Fi network with its name) and `service.phones` (which phone numbers are registered, which handsets are connected), apart from the rest so you can allow them one by one.

## 0.1.5

- An answer that says why a tool could not do its job (a refused sign-in, a system that cannot be reached, an input that does not fit) is marked as failed: the assistant sees an error, and the connection test shows it red.

## 0.1.4

- Each action says which rights it needs (create, read, update, delete, execute), so you can allow them one by one under Rights: switching the Wi-Fi or an outlet needs Execute, renaming or blocking a device Update. The action `call` can do anything and needs all of them but Read. If an AI assistant may already change something here, you accept this once in the row of the tool.

## 0.1.3

- Every tool has a German description too; the German catalogue page shows it instead of the English one.

## 0.1.2

- The findings carry German names (AVM-Netzwerkkarte, FRITZ!Box-Weboberfläche) for the German catalogue page.

## 0.1.1

- When the box cannot be reached, the answer says why: a self-signed certificate CustosHome does not trust yet (with the way to trust it under "Check certificate", or `http://<box>:49000`), a closed port, a name that cannot be resolved, or no answer at all (another VLAN, a second router, a firewall). The reason CustosHome names follows in brackets.
- `fritzbox.box.read` with `ports` says that shares set per device, above all an Exposed Host, are not visible over TR-064, so zero forwardings does not mean the box forwards nothing.
- Setting up: a certificate trusted elsewhere counts only where its names cover the address; the box's certificate names `fritz.box`, not always its IP address.

## 0.1.0

- First version: reads a FRITZ!Box in the home network through TR-064, signed in with its own user (HTTP digest authentication), with only four tools.
- `fritzbox.overview`: model, FRITZ!OS and update, internet line, Wi-Fi networks, devices online, DECT handsets.
- `fritzbox.devices.list`: the devices of the home network; one in detail with its Wi-Fi signal.
- `fritzbox.box.read`: one area (system, internet, Wi-Fi, LAN, mesh, port forwardings, DECT, smart home, telephony, calls, answering machine, event log, updates), or any reading action of TR-064, found with `find` in the description your box serves itself.
- Changes with confirmation: `fritzbox.box.change` (Wi-Fi on or off, wake or rename a device, block or allow its internet, switch an outlet, connect anew, restart) and `call` for any other action; never a factory reset.
- Secrets (Wi-Fi keys, passwords, PINs, the provider's sign-in, session ids) are never shown.
- CustosHome recognises a FRITZ!Box by SSDP, the title of its web page and, as a hint, AVM network cards, and suggests it on the page "Found".
