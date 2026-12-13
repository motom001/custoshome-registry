# Homey

Lets your assistant read your Homey Pro: which rooms there are, which devices are on, open or unreachable, what the temperature did over the day, which flows and moods exist. It changes nothing: every tool only reads.

The package talks to Homey **in the home network**, through its local Web API, with an API key. Nothing goes through the cloud of Athom.

## Setting up

1. Open the Homey web app (my.homey.app), choose your Homey, then **Settings → API Keys → New API Key**.
2. Give it a name such as "CustosHome" and tick **only these read rights**: View devices, View zones, View flows, View moods, View insights, View system. Leave every right that controls or changes something off.
3. Copy the key once; Homey shows it only now.
4. In CustosHome, open the package and set:

| Setting          | What                                                                                                  |
| ---------------- | ----------------------------------------------------------------------------------------------------- |
| Address of Homey | the local address, e.g. `http://192.168.1.30`; an IP address works better inside Docker than `.local` |
| API key          | the key from step 3; CustosHome keeps it sealed, the assistant never sees it                          |

## Tools

Level 1 of the smart home tools of CustosHome ([docs/smart-home-tools.md](https://github.com/motom001/custoshome/blob/main/docs/smart-home-tools.md)): kinds of device and values follow Matter, so the same question works for Homey and Home Assistant.

| Tool                     | What it answers                                                                                |
| ------------------------ | ---------------------------------------------------------------------------------------------- |
| `homey.rooms.list`       | rooms (zones), the floor each lies on, how many devices                                        |
| `homey.devices.list`     | devices with room, kind and main value; filter by `room`, `kind` or part of the name (`query`) |
| `homey.devices.get`      | all values of one device with unit and last change; values without a Matter name under "other" |
| `homey.automations.list` | flows and advanced flows, on or off                                                            |
| `homey.scenes.list`      | moods and their rooms                                                                          |
| `homey.history.get`      | how a value developed over the last hour, day, week or month: lowest, highest, average, last   |
| `homey.system.info`      | model, version, uptime, how many devices are not reachable                                     |

Switching devices, starting flows and moods follow as level 2, each with a preview and a confirmation.
