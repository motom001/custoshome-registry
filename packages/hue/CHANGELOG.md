# Changelog

## 0.2.0

- Connect by pressing the button: type the address, press the button on the bridge, and CustosHome fetches the application key itself. No terminal, no request, no key to copy.
- The certificate of the bridge is checked against the authorities of Philips Hue; only a bridge without their signature still needs a confirmation.

## 0.1.8

- An answer that says why a tool could not do its job (a refused sign-in, a system that cannot be reached, an input that does not fit) is marked as failed: the assistant sees an error, and the connection test shows it red.

## 0.1.7

- The network card of a Hue Bridge (maker Philips Lighting, `00:17:88`) is a hint on the page "Found" of CustosHome, when Omada or AdGuard Home sees it.

## 0.1.6

- The Hue Bridge is recognised by its mDNS announcement (`_hue._tcp`) on the page "Found" of CustosHome.

## 0.1.5

- Descriptions of tool inputs with a comma are no longer cut at it; the cut-off part had added unknown keys to the input schema.

## 0.1.4

- Rooms, devices and scenes answer CustosHome's `home.rooms.list`, `home.devices.list` and `home.scenes.list` too, next to the other smart home systems (`contents/home.yaml`).

## 0.1.3

- `rooms.list` names `in` for every room and zone (null: Hue has no floors), as the shared language `home` 1 asks.

## 0.1.2

- Every tool has a German description too; the German catalogue page shows it instead of the English one.

## 0.1.1

- The description and the changes come in German too (`README.de.md`, `CHANGELOG.de.md`); CustosHome shows them when its interface is German.

## 0.1.0

- First version, level 1 of the smart home tools: rooms and zones, devices, automations, scenes and overview through the local CLIP API v2 of the Hue Bridge, over HTTPS with a pinned certificate. Read only.
