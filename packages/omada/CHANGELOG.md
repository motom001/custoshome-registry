# Changelog

## 0.8.0

- `service.sensors` counts for each access point the connected clients and the Wi-Fi networks it sends, without their names. The numbers belong to the access point from `service.items`; one that is not connected has `null`.

## 0.7.1

- `omada.clients.list` with `known` says which clients are online now and since when. The controller gives a connected client the start of its connection as "last seen", so a camera connected for a week looked as if it had been gone for a week.
- With `known`, `query` and `hours` also find every client connected now, by IP address, vendor and model too; the search of the controller leaves these out. Without `known`, `query` also searches the model and the Wi-Fi network.

## 0.7.0

- `service.sensors` names the gateways, switches and access points that are missing behind its numbers of connected devices (`affected`), each with its site. The ids are those of `service.items`.

## 0.6.1

- `service.items` also says for a network device with the newest firmware that no update waits (`reported` with `update: false`). The controller names no newest version for such a device, often an access point, and the field was missing.

## 0.6.0

- `service.items`, `service.sensors` and `service.wifi` name the address at which you open the controller in the browser (`address`), so that a program that watches a home can link to it. It is the address of the connection; one that only containers can reach is left out.

## 0.5.0

- New tools `service.items` and `service.sensors`: the state, the reason and the firmware of the controller, every network device and every internet line, the number of clients, and what helps (`contents/service.yaml`), for programs that watch a home. They need the CustosHome image of the same day or newer.
- New tool `service.wifi`: the clients of each Wi-Fi network with its name, apart from the rest so you can allow it by itself.

## 0.4.3

- More names count as secrets and stay hidden: every value whose name ends with key (such as WEP and encryption keys) and SNMP communities.

## 0.4.2

- An answer that says why a tool could not do its job (a refused sign-in, a system that cannot be reached, an input that does not fit) is marked as failed: the assistant sees an error, and the connection test shows it red.

## 0.4.1

- Each action says which rights it needs (create, read, update, delete, execute), so you can allow them one by one under Rights: renaming or blocking a client needs Update, a restart or switching a Wi-Fi network Execute. `omada.api.change` with POST can do anything and needs all of them but Read. If an AI assistant may already change something here, you accept this once in the row of the tool.

## 0.4.0

- Several connections: one installed package reaches several Omada controllers, each with its own name, address and sign-in, and the assistant tells them apart (`instances: many`, ADR 0004 of basis-app). The connection you have keeps its settings. Each controller keeps its own access token.

## 0.3.4

- New read tool `omada.discovery.findings`: the MAC and IP address of every connected client, so that CustosHome's page "Found" can hint which package fits a device by the maker of its network card.

## 0.3.3

- Descriptions of tool inputs with a comma are no longer cut at it; the cut-off part had added unknown keys to the input schema.

## 0.3.2

- Every tool has a German description too; the German catalogue page shows it instead of the English one.

## 0.3.1

- Also hides the provider's sign-in data (PPPoE, L2TP, PPTP: user names too), RADIUS passwords (`pwd`) and other credentials.
- Paged lists of `omada.network.read` say how many entries there are, and when the controller holds more than were read.

## 0.3.0

- Reaches the whole Open API of the controller with only eight tools, so an assistant asks for each just once.
- `omada.network.read` reads one area: sites, Wi-Fi networks, networks and VLANs, switch ports with PoE, firmware, the settings (internet, firewall, ACLs, port forwardings, routes, DHCP, DNS, VPN, profiles) and statistics (traffic, channels, interference, foreign access points, health).
- `omada.devices.list` and `omada.clients.list` give one device or client in detail; `known` lists offline clients too.
- `omada.api.read` searches the description of the Open API that the controller serves itself and reads any GET endpoint.
- Changes with confirmation: `omada.network.change` (block, rename, reconnect a client; restart, locate, update a device; Wi-Fi network on or off; switch port and PoE) and `omada.api.change` for any other endpoint. They need an Open API application with the role Admin.
- Secrets of the network (Wi-Fi passwords, VPN keys) are never shown.

## 0.2.1

- The description and the changes come in German too (`README.de.md`, `CHANGELOG.de.md`); CustosHome shows them when its interface is German.

## 0.2.0

- CustosHome recognises this package by its Docker image and suggests it on the page "Found" with the address filled in.

## 0.1.0

- First version: network overview with the internet line, network devices, connected clients, alerts and events, through the Open API of the controller in the home network. Read only.
