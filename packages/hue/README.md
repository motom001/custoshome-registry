# Philips Hue

Lets your assistant read your Philips Hue system: which rooms and zones there are, which lights are on and how bright, whether a motion sensor saw someone, whether a door contact is open, which batteries run low, which scenes and automations exist. It changes nothing: every tool only reads.

The package talks to the **Hue Bridge in the home network**, through its local CLIP API v2, with an application key. Nothing goes through the cloud of Signify, and no Hue account is needed.

It needs a Hue Bridge of the second generation (the square one) or newer with current software. The first, round bridge does not speak the CLIP API v2.

## Setting up

1. In the Hue app, **Settings → Bridges → ⓘ** next to your bridge shows its IP address, for example `192.168.1.40`. Give the bridge a fixed address in your router, so it stays the same.
2. Enter the address at the connection in CustosHome and click **Connect**.
3. Press the round button on top of the bridge and click **I pressed it**.

Done: CustosHome fetches the key itself, stores it sealed and tries the connection. If the button did not register, the page says so and you just press it again.

**CustosHome checks the certificate too.** The bridge speaks HTTPS only, with a certificate signed by Philips Hue. CustosHome checks that signature and then accepts exactly this certificate at this address. Without the signature (some older bridges) the page shows the number of the bridge and asks whether it is yours. Compare it with the ID in the Hue app. Should the bridge later show another certificate (reset, replaced, or someone in between), every tool stops until you connect again.

Hue has no keys that may only read: a key may do everything an app may. The package itself only reads, and the key is never shown to the AI.

**By hand** still works: with an application key you already have, open "Enter address and key by hand", enter both (the address with `https://`) and trust the certificate there.

## Tools

Level 1 of the smart home tools of CustosHome ([docs/smart-home-tools.md](https://github.com/motom001/custoshome/blob/main/docs/smart-home-tools.md)): kinds of device and values follow Matter, so the same question works for Hue, Homey and Home Assistant.

| Tool                   | What it answers                                                                                   |
| ---------------------- | ------------------------------------------------------------------------------------------------- |
| `hue.rooms.list`       | rooms and zones, how many devices each holds, how many of its lights are on                       |
| `hue.devices.list`     | devices with room, kind and main value; filter by `room` (also a zone), `kind` or name (`query`)  |
| `hue.devices.get`      | all values of one device in standard units, with the last change of each sensor value             |
| `hue.automations.list` | automations of the Hue app (wake up, go to sleep, timers …), their kind, on or off                |
| `hue.scenes.list`      | scenes and smart scenes with their room or zone, which are active                                 |
| `hue.system.info`      | model and software of the bridge, how many devices are not reachable, how many wait for an update |

How Hue maps onto the standard:

| Hue                                                   | Standard                                                   |
| ----------------------------------------------------- | ---------------------------------------------------------- |
| light with colour / with dimming / on-off only        | `color_light` / `dimmable_light` / `light`                 |
| smart plug                                            | `plug`                                                     |
| dimmer switch, tap dial, smart button, wall module    | `switch`                                                   |
| secure contact sensor                                 | `contact_sensor`                                           |
| motion sensor, camera with motion                     | `occupancy_sensor`                                         |
| brightness 0–100                                      | `level` in %                                               |
| mirek                                                 | `color_temperature` in K                                   |
| CIE xy colour                                         | `hue` in °, `saturation` in %                              |
| light level (10000 · log10 lux + 1)                   | `illuminance` in lx                                        |
| motion, temperature, contact, battery                 | `occupancy`, `temperature` °C, `contact_open`, `battery` % |
| tamper, button events, effects, Zigbee state, updates | under `other` with Hue's name                              |

Hue has no floors: a zone such as "Ground floor" stands in, and the `room` filter finds it. The bridge keeps no history of values, so there is no `history.get`; `devices.get` shows when each sensor value last changed. Switching lights and starting scenes follow as level 2, each with a preview and a confirmation.
