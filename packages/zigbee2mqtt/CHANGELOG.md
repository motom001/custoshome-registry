# Changelog

## 0.2.5

- An answer that says why a tool could not do its job (a refused sign-in, a system that cannot be reached, an input that does not fit) is marked as failed: the assistant sees an error, and the connection test shows it red.

## 0.2.4

- Descriptions of tool inputs with a comma are no longer cut at it; the cut-off part had added unknown keys to the input schema.

## 0.2.3

- Rooms, devices and scenes answer CustosHome's `home.rooms.list`, `home.devices.list` and `home.scenes.list` too, next to the other smart home systems (`contents/home.yaml`).

## 0.2.2

- Every tool has a German description too; the German catalogue page shows it instead of the English one.

## 0.2.1

- The description and the changes come in German too (`README.de.md`, `CHANGELOG.de.md`); CustosHome shows them when its interface is German.

## 0.2.0

- CustosHome recognises this package by its Docker image and suggests it on the page "Found" with the address filled in.

## 0.1.0

- First version, level 1 of the smart home tools: rooms, devices, scenes and overview of Zigbee2MQTT, read once over the WebSocket of its frontend. Read only.
