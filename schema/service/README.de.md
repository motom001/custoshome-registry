# Die gemeinsame Sprache `service`

[English](README.md) · **Deutsch**

Ein Paket kann sagen, wie es dem Dienst geht, den es anbindet: was es zu überwachen gibt, Zustand und Grund, die laufende Version, ein paar Zahlen und was hilft. Programme, die einen Haushalt überwachen, etwa DomusVigil, fragen CustosHome einmal und bekommen die Antwort jedes Pakets in einer Form ([ADR 0004 von CustosHome](https://github.com/motom001/custoshome/blob/main/docs/adr/0004-packages-say-how-their-service-is-doing.de.md)). [`1.json`](1.json) ist Fassung 1 dieser Form als JSON-Schema.

- **Eintrag** (`items`): `id`, `name`, `kind` (`container`, `device`, `app`, `repository`, `other`), `status` (`ok`, `degraded`, `down`, `unknown`), `reasons` (genau dann leer, wenn `ok`), `version` (oder null). Freiwillig: `reported` (das Update, das das System selbst meldet), `lookup` (wo man eine neuere Version nachsehen kann; das Paket tut es nicht), `image`.
- **Messwert** (`sensors`): `id`, `item`, `name`, `name_de`, `value` (null, wenn er sich nicht lesen lässt), `unit`, freiwillig `normal`.
- **Adresse** (`address`, freiwillig, neben der Liste): wo ein Mensch das System im Browser öffnet, mit `http://` oder `https://`, ohne Zugangsdaten und ohne Abfrageteil. CustosHome gibt sie in der `source` jedes Eintrags weiter. Ein Paket, das sie nicht sicher kennt, lässt sie weg; eine Adresse, die nur Container erreichen, gehört nie hinein.
- Eine `id` beginnt mit dem Kurznamen des Systems und einem Doppelpunkt und bleibt nach Neustart und Update gleich.
- Ein Paket rät nie. Ein System, das es nicht erreicht, ist ein Eintrag mit `down` und `not_reachable`, und die Antwort trägt `failed`.
- Namen von WLANs und Rufnummern gehören in ein eigenes Werkzeug, damit man sie einzeln erlauben kann.

## Angeben

`contents/service.yaml`, im Manifest unter `contents.service` genannt:

```yaml
- { key: "service.items:1", name: State of Demo, tool: service.items }
- { key: "service.sensors:1", name: Numbers of Demo, tool: service.sensors }
- key: "service.help.not_reachable:1"
  name: Demo does not answer
  means: CustosHome does not reach Demo in the home network.
  steps: [Check that Demo is on.]
  de:
    name: Demo antwortet nicht
    means: CustosHome erreicht Demo im Heimnetz nicht.
    steps: [Prüfen, ob Demo an ist.]
```

Jeder Grund, den das Paket nennen kann, hat sein `service.help.<Grund>`, auf Englisch und Deutsch mit gleich vielen Schritten. `not_reachable`, `access_denied`, `answer_unusable` und `certificate_changed` heißen in jedem Paket dasselbe.

## Ein Paket schreiben und prüfen

`code/service.h` schreibt die Antworten in C. Es ist in jedem Paket dieselbe Datei; die Tests vergleichen die Kopien. Ein Paket, das seine Adresse nennt, nimmt dazu `code/service_address.h`: `service_browser` gibt die Adresse nur zurück, wenn ein Browser zu Hause sie sicher öffnen kann, und `service_begin_at` beginnt die Antwort mit ihr. Jedes Paket prüft seine Antworten in seinem eigenen Test, mit ausgedachten Daten:

```ts
import { serviceProblems } from "../../../scripts/service.ts";

it("says how it is doing, in service 1", async () => {
  expect(serviceProblems("items", (await call("demo.service.items")).data, "demo")).toEqual([]);
});
```

`serviceProblems` nennt alle Probleme auf einmal, auch eine doppelte Kennung und einen Grund ohne Hilfe.
