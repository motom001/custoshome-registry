# ESPHome

Lets your assistant look after your [ESPHome](https://esphome.io) devices: which ones are offline or have an update open, why a sensor is silent, what stands in a configuration. It edits configurations and installs firmware. Every change shows a preview first, with ESPHome's own verdict on the new configuration, and waits for your confirmation.

The package talks only to **your own ESPHome** (the container `ghcr.io/esphome/esphome`, whose web interface is called ESPHome Device Builder), never to a cloud and never to the devices themselves.

## Setting up

You need **ESPHome 2026.12 or newer**. In CustosHome open the package and set:

| Setting                | What                                                                                                                                  |
| ---------------------- | ------------------------------------------------------------------------------------------------------------------------------------- |
| Address of ESPHome     | the address you open ESPHome with, e.g. `http://192.168.1.50:6052`                                                                    |
| User name and password | only if ESPHome asks for a sign-in (`ESPHOME_USERNAME` and `ESPHOME_PASSWORD` of the container); CustosHome keeps the password sealed |

Then allow the tools that change something in the rights matrix of CustosHome, if you want them. Creating, changing, archiving and running firmware are separate rights. With `https` and a self-signed certificate, check and trust its fingerprint in the Settings tab of the package.

## Tools

| Tool                        | What it does                                                                                 |
| --------------------------- | -------------------------------------------------------------------------------------------- |
| `esphome.system.info`       | version, devices online and offline, open updates, running jobs, names in `secrets.yaml`     |
| `esphome.devices.list`      | devices with state, area, address, firmware and what is open                                 |
| `esphome.devices.get`       | one device in detail, with its last firmware jobs                                            |
| `esphome.devices.logs`      | the live log for up to 20 seconds, by level and tag                                          |
| `esphome.configs.read`      | a configuration or an earlier version of it                                                  |
| `esphome.configs.history`   | the versions ESPHome keeps                                                                   |
| `esphome.configs.search`    | a text in all configurations                                                                 |
| `esphome.configs.validate`  | errors and warnings of ESPHome for a saved configuration                                     |
| `esphome.jobs.list`         | firmware jobs with state and error                                                           |
| `esphome.jobs.get`          | progress and last lines of a job                                                             |
| `esphome.catalog.search`    | boards and components                                                                        |
| `esphome.catalog.component` | the fields of a component                                                                    |
| `esphome.configs.change`    | edit, create, name, archive and bring back configurations, go back to an earlier version     |
| `esphome.firmware.run`      | build, install (also on several devices), cancel, clean, drop an update waiting for a device |

## Good to know

- **Passwords and keys stay hidden.** Where a configuration holds one openly, the assistant sees `<hidden>`, also in logs, search results and previews. `secrets.yaml` is never read, only the names in it. The package recognises secrets by the name of the field and by their form; one in an unusual place, such as a comment without a field name, can slip through. The safest place is `secrets.yaml`.
- **Saving is not installing.** A changed configuration reaches the device only with an install. A configuration with errors is never installed.
- **An install has no undo over the air** if the new firmware loses Wi-Fi; then only a cable helps. A device that is offline gets the update when it is back.
- **ESPHome keeps earlier versions** of configurations while its version history is on (it is unless you switched it off).
- **Not possible** with the package: the first install on a new device (needs a cable), changing `secrets.yaml`, changing a host name, deleting for good, taking over newly found devices. Do these in ESPHome.
- To switch lamps or read sensors use the package of the system the devices report to, such as Home Assistant.
- Checked with ESPHome 2026.12.2 (Device Builder 1.30.2).
