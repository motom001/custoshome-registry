# Zigbee2MQTT

Lets your assistant read your Zigbee network in Zigbee2MQTT: which devices are on, open or not reachable, what the sensors measure, which batteries run low, which groups and scenes exist. It changes nothing: every tool only reads.

The package talks to Zigbee2MQTT **in the home network**, over the WebSocket of its frontend. Right after it opens, Zigbee2MQTT sends what it knows (bridge, devices, groups, the last state of every device); the package reads that once, sends nothing and closes. Nothing goes through a cloud, and no MQTT broker needs to be reachable.

## Setting up

1. The frontend of Zigbee2MQTT must be on (`frontend: true` or `frontend: { enabled: true }` in its `configuration.yaml`, port 8080 unless changed).
2. If the frontend has an `auth_token`, keep it at hand.
3. Rooms come from the friendly names: name a device `Kitchen/Ceiling lamp` (the topic convention of Zigbee2MQTT) and it is in the room "Kitchen". Zigbee groups work as rooms in the filter, too.
4. In CustosHome, open the package and set:

| Setting                             | What                                                                                              |
| ----------------------------------- | ------------------------------------------------------------------------------------------------- |
| Address of the Zigbee2MQTT frontend | e.g. `http://192.168.1.50:8080`; with a `base_url` add it, e.g. `http://192.168.1.50:8080/z2m`    |
| Frontend token                      | the `auth_token` of the frontend, if set; CustosHome keeps it sealed, the assistant never sees it |

## Tools

Level 1 of the smart home tools of CustosHome ([docs/smart-home-tools.md](https://github.com/motom001/custoshome/blob/main/docs/smart-home-tools.md)): kinds of device and values follow Matter, so the same question works for Zigbee2MQTT, Homey and Home Assistant.

| Tool                       | What it answers                                                                                           |
| -------------------------- | --------------------------------------------------------------------------------------------------------- |
| `zigbee2mqtt.rooms.list`   | rooms from the friendly names with how many devices, and the Zigbee groups                                |
| `zigbee2mqtt.devices.list` | devices with room, kind and main value; filter by `room` (or group), `kind` or part of the name (`query`) |
| `zigbee2mqtt.devices.get`  | all values of one device with unit, model and maker, groups, last seen; the rest under "other"            |
| `zigbee2mqtt.scenes.list`  | the scenes stored in the groups                                                                           |
| `zigbee2mqtt.system.info`  | version, bridge online, coordinator and channel, devices not reachable, whether joining is open           |

Zigbee2MQTT keeps no automations and no history, so `automations.list` and `history.get` of the standard are left out. Values have one time each: when the device was last seen (with `last_seen` on in Zigbee2MQTT's settings). Switching devices and recalling scenes follow as level 2, each with a preview and a confirmation.
