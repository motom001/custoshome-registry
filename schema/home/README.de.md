# Die gemeinsame Sprache `home`

[English](README.md) · **Deutsch**

Smart-Home-Pakete (Home Assistant, Homey, Hue, Zigbee2MQTT …) antworten auf `rooms.list`, `devices.list`, `devices.get` und `scenes.list` in derselben Form, damit CustosHome alle Systeme auf einmal fragen kann (CustosHome ADR 0003). [`1.json`](1.json) ist Version 1 dieser Form als JSON Schema; die lesbare Form mit den Gerätearten, Werten und Einheiten ist [Smart-Home-Werkzeuge](https://github.com/motom001/custoshome/blob/main/docs/smart-home-tools.de.md).

- **Raum:** `id`, `name`, `in` (Stockwerk oder Bereich drumherum, oder null), `devices` (Anzahl).
- **Gerät:** `id`, `name`, `room` (oder null), `kind`, `values`, `reachable`, wahlweise `other`.
- **Szene:** `id`, `name`, `room` (oder null), wahlweise `active`.
- Eine `id` beginnt mit dem Kurznamen des Systems und einem Doppelpunkt (`hue:…`, `ha:…`).
- Ein Paket darf eigene Felder ergänzen. Ein Wert, der nicht in der Tabelle steht, kommt unter `other`, nie unter `values`.

## Ein Paket prüfen

Jedes Paket prüft seine Antworten in seinem eigenen Test, mit seinem eigenen ausgedachten Zuhause:

```ts
import { homeProblems } from "../../../scripts/home.ts";

it("speaks the shared language home 1", async () => {
  expect(homeProblems("rooms.list", (await call("hue.rooms.list")).data)).toEqual([]);
});
```

`homeProblems` nennt alle Probleme auf einmal (`/values/level/unit must be equal to constant`).
