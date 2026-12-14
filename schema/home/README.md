# The shared language `home`

**English** · [Deutsch](README.de.md)

Smart home packages (Home Assistant, Homey, Hue, Zigbee2MQTT …) answer `rooms.list`, `devices.list`, `devices.get` and `scenes.list` in the same shape, so CustosHome can ask every system at once (CustosHome ADR 0003). [`1.json`](1.json) is version 1 of that shape as JSON Schema; the readable form, with the kinds of device, the values and their units, is [Smart home tools](https://github.com/motom001/custoshome/blob/main/docs/smart-home-tools.md).

- **Room:** `id`, `name`, `in` (floor or area around it, or null), `devices` (number).
- **Device:** `id`, `name`, `room` (or null), `kind`, `values`, `reachable`, optionally `other`.
- **Scene:** `id`, `name`, `room` (or null), optionally `active`.
- An `id` starts with the short name of the system and a colon (`hue:…`, `ha:…`).
- A package may add fields of its own. A value that is not in the table goes under `other`, never under `values`.

## Checking a package

Each package checks its answers in its own test, with its own made-up home:

```ts
import { homeProblems } from "../../../scripts/home.ts";

it("speaks the shared language home 1", async () => {
  expect(homeProblems("rooms.list", (await call("hue.rooms.list")).data)).toEqual([]);
});
```

`homeProblems` names every problem at once (`/values/level/unit must be equal to constant`).
