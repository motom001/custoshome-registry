# Changelog

## 0.3.7

- The network keys of Z-Wave and Zigbee are hidden in `homey.home.read`, however deep they stand in the answer (`networkKeys`, `expandedNetworkKeys` were shown until now), and so is every value whose name ends with key. If an AI assistant has read `/api/manager/zwave/state` before, delete that chat.
- A path that names a single secret setting of an app no longer shows its value.

## 0.3.6

- An answer that says why a tool could not do its job (a refused sign-in, a system that cannot be reached, an input that does not fit) is marked as failed: the assistant sees an error, and the connection test shows it red.

## 0.3.5

- Each action says which rights it needs (create, read, update, delete, execute), so you can allow them one by one under Rights: switching a device needs Execute, renaming it Update, a new flow Create. `homey.api.change` with POST can do anything and needs all of them but Read. If an AI assistant may already change something here, you accept this once in the row of the tool.

## 0.3.4

- The Homey Pro is recognised by its mDNS announcement (`_homey._tcp`) on the page "Found" of CustosHome.

## 0.3.3

- Descriptions of tool inputs with a comma are no longer cut at it; the cut-off part had made the input schema invalid (for `homey.home.read` the AI assistant did not get the tool at all).

## 0.3.2

- Rooms, devices and scenes answer CustosHome's `home.rooms.list`, `home.devices.list` and `home.scenes.list` too, next to the other smart home systems (`contents/home.yaml`).

## 0.3.1

- Every tool has a German description too; the German catalogue page shows it instead of the English one.

## 0.3.0

- Changes with confirmation, each tool off until allowed, the preview names before and after: `homey.devices.control` (set a device value, start a flow, set a mood), `homey.home.change` (rename a device, move it to another room, set a variable), `homey.flows.change` (switch a flow on or off, edit it, create one; cards are checked against what Homey offers) and `homey.api.change` for any other change of devices, flows, Logic, zones, moods and Insights. They need the matching rights of the API key (README).
- `homey.automations.list` shows one flow with every card, its arguments and delays, and the folders.
- `homey.home.read` reads variables, users, every Insights log, the flow cards Homey offers, flow folders, tags, apps, and any GET path of the Web API.
- `homey.history.get` reads any Insights log too (`log`), and yes/no values.
- A name that fits several devices or flows is no longer guessed: the answer names them.
- API keys, passwords, tokens and e-mail addresses are never shown.

## 0.2.1

- The description and the changes come in German too (`README.de.md`, `CHANGELOG.de.md`); CustosHome shows them when its interface is German.

## 0.2.0

- CustosHome recognises this package by its Docker image and suggests it on the page "Found" with the address filled in.

## 0.1.0

- First version, level 1 of the smart home tools: rooms, devices, flows, moods, history and overview through the local API of Homey. Read only.
