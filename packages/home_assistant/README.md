# Home Assistant

Lets your assistant use all of Home Assistant through CustosHome with 20 tools: read devices, rooms, registries, integrations, repairs, logs, energy, add-ons, history and statistics; switch and set things; rename entities and devices and put them into areas; create, change and delete automations, scripts and scenes, areas, helpers, dashboards and more, many at once; and set up integrations. Every change shows a preview with before and after and waits for your confirmation, behind the rights matrix and the log of CustosHome. One connection in claude.ai is enough for Home Assistant and every other system of the home.

## Set up

1. Create a long-lived access token in Home Assistant (profile, Security). Registries, integrations, repairs, logs, energy, add-ons and editing automations need an administrator; a user of its own for CustosHome keeps its changes apart in the logbook.
2. In CustosHome install this package and enter under **Settings** the address (for example `http://192.168.1.20:8123`) and the token. The token is stored sealed and never shown again.
3. In the rights matrix of CustosHome, allow the write tools you want (`home_assistant.setup.change`, `home_assistant.integrations.change`, `home_assistant.dashboards.change`, `home_assistant.automations.change`, `home_assistant.home.change`, `home_assistant.api.change`); they are off for a new connection. Create, change and delete are separate rights: you can allow creating and keep deleting on "ask".

## Standard tools

With the same address and token the package also brings the smart home standard tools of CustosHome ([docs/smart-home-tools.md](https://github.com/motom001/custoshome/blob/main/docs/smart-home-tools.md)), read over the REST API of Home Assistant. They name kinds of device and values after Matter, exactly like the Homey package, so one question gets the same kind of answer from both systems. They only read.

| Tool                              | What it answers                                                                        |
| --------------------------------- | -------------------------------------------------------------------------------------- |
| `home_assistant.rooms.list`       | areas, the floor each lies on, how many devices                                        |
| `home_assistant.devices.list`     | lights, switches, thermostats, covers, locks, sensors … with room, kind and main value |
| `home_assistant.devices.get`      | all standard values of one device, last change, reachable or not                       |
| `home_assistant.automations.list` | automations, on or off, last run                                                       |
| `home_assistant.scenes.list`      | scenes and their areas                                                                 |
| `home_assistant.history.get`      | how a value developed over the last hour, day, week or month                           |
| `home_assistant.system.info`      | version, how many devices are not reachable                                            |

Areas are read with a template (`POST /api/template`), which only renders and changes nothing. Sensors count as devices only with a device class the standard knows (temperature, humidity, CO₂, power, energy, battery, door, window, motion …).

## Everything else

The package reads the REST API and the WebSocket API of Home Assistant (`/api/websocket`), the same ones its own interface uses. Five tools read, six change.

| Tool                                 | What it does                                                                                                                                                                                               |
| ------------------------------------ | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `home_assistant.config.read`         | entity and device registries, areas, floors and labels, integrations, repairs and waiting updates, system log, add-ons, energy settings, core                                                              |
| `home_assistant.automations.read`    | automations, scripts and scenes; one with its whole configuration and its last runs; one run with its steps (trace)                                                                                        |
| `home_assistant.data.read`           | states and attributes of any entity, history, long-term statistics, logbook, templates, the actions there are with their fields                                                                            |
| `home_assistant.api.read`            | any other reading command of the WebSocket API, any GET of the REST API                                                                                                                                    |
| `home_assistant.setup.read`          | floors, areas, labels, categories, helpers, zones, people, tags, dashboards and what is on them, resources, blueprints, integrations that can be set up, what Home Assistant found                         |
| `home_assistant.home.change`         | call an action, rename entities and devices and move them to areas, labels, create areas, floors and labels, energy settings, reload an integration                                                        |
| `home_assistant.setup.change`        | create, change and delete up to 100 entries at once: everything `setup.read` reads plus entities, devices and integrations                                                                                 |
| `home_assistant.integrations.change` | set up integrations and the helpers that are integrations (template, group, utility meter …), reconfigure them, change their options, accept or ignore what was found                                      |
| `home_assistant.dashboards.change`   | write what is on a dashboard, whole or view by view                                                                                                                                                        |
| `home_assistant.automations.change`  | create, change and delete automations, scripts and scenes, up to 50 at once; switch automations on and off; run them                                                                                       |
| `home_assistant.api.change`          | any other command of the WebSocket API or POST and DELETE of the REST API                                                                                                                                  |
| `home_assistant.service.items`       | says whether Home Assistant runs, whether integrations fail to load or a serious repair is open, which version runs and which update Home Assistant itself reports                                         |
| `home_assistant.service.sensors`     | counts waiting updates, open repairs, integrations that do not load, devices and devices not reachable, and names them; also counts entities and says when Home Assistant was last backed up automatically |

- **Many at once:** one preview and one confirmation for the whole list. What exists already is not created twice, so the same list can be sent again; an entry that fails is named and does not stop the others.
- **Deleting** shows which automations, scripts and scenes use the entry. It can only be undone with a backup of Home Assistant; make one first (action `backup.create` or `backup.create_automatic` through `home_assistant.home.change`).
- **Passwords:** what an integration asks for passes through the chat when the assistant answers the form. Set up such an integration in Home Assistant itself if you do not want that. Sign-ins in the browser you always do yourself.
- **Not possible** through the API of Home Assistant: editing `configuration.yaml` and other files, and installing custom components without HACS.
- **Previews:** every change first says what would happen, with the value before and after; for automations, scripts and scenes the whole configuration before and after, or "new". Only after your confirmation does the package change anything.
- **Secrets** (tokens, passwords, codes, webhook ids, picture addresses with a token) are shown as `(hidden)`, also inside automations and traces. When the assistant sends a configuration back with `(hidden)` unchanged, the package puts the old value back.
- Automations, scripts and scenes are saved like the editor of Home Assistant does (`/api/config/<kind>/config/<id>`), so Home Assistant checks and reloads them at once. Items defined in YAML outside the editor are only read.
- **Last backup** (`home_assistant:last_backup`): the last successful automatic backup, from the sensor of the integration Backup. Home Assistant does not count backups started by hand there. Empty means that there was no automatic backup yet; when the sensor is missing, disabled or not available, the value is left out.
- Camera pictures are never read.
- The WebSocket API needs a CustosHome whose package runner sends messages after the sign-in (`net_ws` with `send`); an older one says so instead of answering.

Until 0.3 the package also passed the tools of Home Assistant's own MCP server through. They each needed their own permission and are covered by the tools above, so 0.4 leaves them out; the integration "Model Context Protocol Server" in Home Assistant is no longer needed for CustosHome.
