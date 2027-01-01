# Changelog

## 0.10.0

- `service.sensors` says when Home Assistant last made an automatic backup of itself (`home_assistant:last_backup`), so that you see it before an update. Backups started by hand do not count.

## 0.9.1

- The energy settings work with Home Assistant 2027.1, which puts every source, device and fixed cost into three lists (`sources`, `devices`, `fixed_costs`). `config.read` with `energy` shows each setting once instead of in both forms, and `energy_update` changes the new lists, fixed costs among them. Older versions of Home Assistant keep their lists.

## 0.9.0

- `service.sensors` counts devices as Home Assistant does: `registry_devices` are the devices that are not disabled, `unreachable_devices` those of which every active entity is unavailable. `devices` and `unreachable` count entities, as before, and are now called so. A limit you set for them stays; for devices, set one on the new values.
- `service.sensors` names the entries behind its numbers (`affected`), each with the way to its page: devices not reachable with their room, integrations that do not load with the error, waiting updates with the new version, open repairs with their severity. An integration named after a mail address appears by its type, and addresses in an error text lose their sign-in and query.

## 0.8.0

- `service.items` and `service.sensors` name the address at which you open Home Assistant in the browser (`address`), so that a program that watches a home can link to it: the external address set in Home Assistant, else the internal one, else the address of the connection. An address only containers can reach is left out.

## 0.7.0

- New tools `service.items` and `service.sensors`: the state, the reason and the running version of Home Assistant, waiting updates, open repairs and integrations that do not load, and what helps (`contents/service.yaml`), for programs that watch a home. They need the CustosHome image of the same day or newer.

## 0.6.1

- The keys of Z-Wave, Zigbee and Thread networks are hidden in every answer, also as a list or deep inside, and so are lists of secrets.

## 0.6.0

- Set up a whole home through the assistant: `home_assistant.setup.change` creates, changes and deletes up to 100 floors, areas, labels, categories, helpers, zones, people, tags, dashboards, resources, credentials, blueprints, entities, devices or integrations in one call, with one preview and one confirmation. Nothing is created twice, and one entry that fails does not stop the others.
- `home_assistant.integrations.change` sets up integrations and the helpers that are integrations (template, group, utility meter …), changes their options and accepts or ignores what Home Assistant found.
- `home_assistant.dashboards.change` writes what is on a dashboard, whole or view by view.
- `home_assistant.automations.change` saves or deletes up to 50 automations, scripts and scenes at once with `items`.
- `home_assistant.setup.read` reads all of this. The new tools are off for an AI assistant until you allow them under Rights; create, change and delete are separate.

## 0.5.2

- An answer that says why a tool could not do its job (a refused sign-in, a system that cannot be reached, an input that does not fit) is marked as failed: the assistant sees an error, and the connection test shows it red.

## 0.5.1

- Each action says which rights it needs (create, read, update, delete, execute), so you can allow them one by one under Rights: switching a light needs Execute, a new area Create, deleting an automation Delete. `home_assistant.api.change` can do anything and needs all of them but Read. If an AI assistant may already change something here, you accept this once in the row of the tool.

## 0.5.0

- Several connections: one installed package reaches several Home Assistants, each with its own name, address and sign-in, and the assistant tells them apart (`instances: many`, ADR 0004 of basis-app). The connection you have keeps its settings.

## 0.4.4

- Descriptions of tool inputs with a comma are no longer cut at it; the cut-off part had added unknown keys to the input schema.

## 0.4.3

- Rooms, devices and scenes answer CustosHome's `home.rooms.list`, `home.devices.list` and `home.scenes.list` too, next to the other smart home systems (`contents/home.yaml`).

## 0.4.2

- `devices.list` and `devices.get` give the time of a change in UTC with `Z` (`2026-12-13T09:15:00Z`), as the shared language `home` 1 asks, and null when Home Assistant has none.

## 0.4.1

- Every tool has a German description too; the German catalogue page shows it instead of the English one.

## 0.4.0

- All of Home Assistant in seven more tools, through its REST and WebSocket API: `config.read` (entity and device registries, areas, floors, labels, integrations, repairs, system log, add-ons, energy, core), `automations.read` (automations, scripts, scenes with configuration, runs and traces), `data.read` (states, history, long-term statistics, logbook, templates, actions), `api.read` (any reading command or GET).
- Changes with a preview of before and after and your confirmation: `home.change` (call an action, rename entities and devices and move them to areas, labels, create areas, floors and labels, energy settings, reload an integration), `automations.change` (create, change, delete, switch and run automations, scripts and scenes), `api.change` (any other command).
- Secrets show as (hidden), also inside automations and traces; sent back unchanged, they keep their old value.
- The pass-through of Home Assistant's own MCP server is gone: the tools above cover it with far fewer permissions to grant.
- Needs a current CustosHome whose package runner sends WebSocket messages after the sign-in.

## 0.3.1

- The description and the changes come in German too (`README.de.md`, `CHANGELOG.de.md`); CustosHome shows them when its interface is German.

## 0.3.0

- CustosHome recognises this package by its Docker image and suggests it on the page "Found" with the address filled in.

## 0.2.0

- Smart home standard tools of CustosHome over the REST API (rooms, devices, automations, scenes, history, overview), kinds and values after Matter like the Homey package. Read only. The settings moved under `code`; their keys stay the same.

## 0.1.0

- First version: passes the tools of Home Assistant's MCP server through. Reading tools are open to a new connection; every other tool asks for confirmation per call.
