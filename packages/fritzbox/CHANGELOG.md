# Changelog

## 0.1.1

- Says why the FRITZ!Box cannot be reached, with the reason CustosHome gives. Over HTTPS an untrusted certificate showed as "cannot be reached"; now the answer names the certificate and how to trust it for exactly this address (with port 49443), or to use HTTP on port 49000.
- Tested over HTTPS with a trusted self-signed certificate, as the box shows on port 49443.

## 0.1.0

- First version: reads a FRITZ!Box in the home network through TR-064, signed in with its own user (HTTP digest authentication), with only four tools.
- `fritzbox.overview`: model, FRITZ!OS and update, internet line, Wi-Fi networks, devices online, DECT handsets.
- `fritzbox.devices.list`: the devices of the home network; one in detail with its Wi-Fi signal.
- `fritzbox.box.read`: one area (system, internet, Wi-Fi, LAN, mesh, port forwardings, DECT, smart home, telephony, calls, answering machine, event log, updates), or any reading action of TR-064, found with `find` in the description your box serves itself.
- Changes with confirmation: `fritzbox.box.change` (Wi-Fi on or off, wake or rename a device, block or allow its internet, switch an outlet, connect anew, restart) and `call` for any other action; never a factory reset.
- Secrets (Wi-Fi keys, passwords, PINs, the provider's sign-in, session ids) are never shown.
- CustosHome recognises a FRITZ!Box by SSDP, the title of its web page and, as a hint, AVM network cards, and suggests it on the page "Found".
