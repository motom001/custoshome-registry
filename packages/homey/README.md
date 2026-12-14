# Homey

Lets your assistant read your Homey Pro or Homey Self-Hosted Server: which rooms there are, which devices are on, open or unreachable, what the temperature did over the day, which flows exist and what each does card by card, variables, users and every Insights log. Where you allow it, it also changes something: sets a device value, starts a flow or mood, renames a device or moves it to another room, sets a variable, switches a flow on or off, edits or creates a flow. Every change first shows what would happen, before and after, and runs only after you confirmed it.

The package talks to Homey **in the home network**, through its local Web API, with an API key. Nothing goes through the cloud of Athom.

## Setting up

1. Open the Homey web app (my.homey.app), choose your Homey, then **Settings → API Keys → New API Key**.
2. Give it a name such as "CustosHome" and tick the rights for what the assistant may do. For reading: view devices, zones, flows, moods, Insights, Logic (variables), users, apps and system (scopes `homey.*.readonly`). Only for the write tools you allow, add the matching rights:

   | Write tool              | Rights                                                                       |
   | ----------------------- | ---------------------------------------------------------------------------- |
   | `homey.devices.control` | control devices (`homey.device.control`), start flows, set moods             |
   | `homey.home.change`     | manage devices (`homey.device`), manage Logic (`homey.logic`)                |
   | `homey.flows.change`    | manage flows (`homey.flow`)                                                  |
   | `homey.api.change`      | the right of what it changes (devices, flows, Logic, zones, moods, Insights) |

   A right left off stays off: Homey refuses with 403 and the package says so.

3. Copy the key once; Homey shows it only now.
4. In CustosHome, open the package and set:

| Setting          | What                                                                                                  |
| ---------------- | ----------------------------------------------------------------------------------------------------- |
| Address of Homey | the local address, e.g. `http://192.168.1.30`; an IP address works better inside Docker than `.local` |
| API key          | the key from step 3; CustosHome keeps it sealed, the assistant never sees it                          |

## Tools

Level 1 of the smart home tools of CustosHome ([docs/smart-home-tools.md](https://github.com/motom001/custoshome/blob/main/docs/smart-home-tools.md)): kinds of device and values follow Matter, so the same question works for Homey and Home Assistant.

| Tool                     | What it answers                                                                                                                                                                                   |
| ------------------------ | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `homey.rooms.list`       | rooms (zones), the floor each lies on, how many devices                                                                                                                                           |
| `homey.devices.list`     | devices with room, kind and main value; filter by `room`, `kind` or part of the name (`query`)                                                                                                    |
| `homey.devices.get`      | all values of one device with unit and last change; values without a Matter name under "other"                                                                                                    |
| `homey.automations.list` | flows and advanced flows with folder, on or off; with `flow` one flow with every card (when, and if, then, with delays), its card ids and arguments                                               |
| `homey.scenes.list`      | moods and their rooms                                                                                                                                                                             |
| `homey.history.get`      | how a value developed over the last hour, day, week or month: lowest, highest, average, last; with `log` any Insights log                                                                         |
| `homey.system.info`      | model, version, uptime, how many devices are not reachable                                                                                                                                        |
| `homey.home.read`        | one `area`: variables, users (home, away, asleep), Insights logs, the flow cards Homey offers (what a new flow is built from), flow folders, tags, apps; or `path`: any GET below `/api/manager/` |

Write tools, each off until an admin allows it in the rights of CustosHome, each with a preview (before and after) and a confirmation, every call in the log:

| Tool                    | What it changes                                                                                                                                                              |
| ----------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `homey.devices.control` | `device_set` a value of a device (on/off, level, target temperature, position …), `flow_start`, `mood_set`                                                                   |
| `homey.home.change`     | `device_rename`, `device_move` into another room, `variable_set` a Logic variable                                                                                            |
| `homey.flows.change`    | `flow_on` / `flow_off`, `flow_update` (only the fields given: name, folder, cards), `flow_create`; cards are checked against what Homey offers; flows are never deleted here |
| `homey.api.change`      | POST, PUT or DELETE to the Web API, only for devices, flows, Logic, zones, moods and Insights; never users, system, updates or apps                                          |

API keys, passwords, tokens and e-mail addresses are never shown, also not in answers of `path`.
