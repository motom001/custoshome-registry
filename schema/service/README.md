# The shared language `service`

**English** · [Deutsch](README.de.md)

A package can say how the service it connects is doing: what there is to watch, its state and the reason, the running version, a few numbers, and what helps. Programs that watch a home, such as DomusVigil, ask CustosHome once and get the answer of every package in one shape ([CustosHome ADR 0004](https://github.com/motom001/custoshome/blob/main/docs/adr/0004-packages-say-how-their-service-is-doing.md)). [`1.json`](1.json) is version 1 of that shape as JSON Schema.

- **Item** (`items`): `id`, `name`, `kind` (`container`, `device`, `app`, `repository`, `other`), `status` (`ok`, `degraded`, `down`, `unknown`), `reasons` (empty exactly when `ok`), `version` (or null). Optional: `reported` (the update the system itself reports), `lookup` (where a newer version can be looked up; the package does not do it), `image`, `labels`.
- **Labels** (`labels` of an item, optional): by which an app says who it is, under their full names and unchanged: `de.basis-app.schema`, `de.basis-app.id`, `org.opencontainers.image.title`, `org.opencontainers.image.source` ([what they mean](https://github.com/motom001/basis-app/blob/main/docs/guides/container-labels.md)). Only those that are set; left out when none is, or when the answer would be too large with them. Never another label, because labels can hold secrets. They are text from a stranger: only for showing and sorting, never for rights or trust.
- **Sensor** (`sensors`): `id`, `item`, `name`, `name_de`, `value` (null when it cannot be read), `unit`, optionally `normal` and `affected`.
- **Last backup** (sensor `<package>:last_backup`, optional): when the service was last backed up, so that a person sees it before an update. `item` is the application itself, `name` "Last backup", `name_de` "Letzte Sicherung", `unit` null. `value` is the time of the last successful backup in UTC, such as `2026-12-30T03:00:00Z`; attempts do not count. Null means here that there is no backup yet; a package that cannot find out leaves the sensor out.
- **Affected entries** (`affected` of a sensor, optional): which ones the number is about, such as the devices that do not answer. Each has `id` (the same from answer to answer) and `name`, optionally `detail` (short: room, error text, version) and the way to its page: `path` from the address of the system on, or `link` with `https://` when the page is elsewhere. At most 100; `value` stays the whole number. Left out, the package does not know them; an empty list says that none is affected. No secrets, no measured values.
- **Address** (`address`, optional, beside the list): where a person opens the system in the browser, with `http://` or `https://`, without credentials and query. CustosHome passes it on in the `source` of every entry. A package that does not know it for sure leaves it out; an address only containers can reach never belongs there.
- An `id` starts with the short name of the system and a colon, and stays the same after a restart or an update.
- A package never guesses. A system it cannot reach is one item with `down` and `not_reachable`, and the answer has `failed`.
- Names of Wi-Fi networks and phone numbers go into a tool of their own, so they can be allowed by themselves.

## Declaring it

`contents/service.yaml`, named in the manifest under `contents.service`:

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

Every reason the package can give has its `service.help.<reason>`, in English and German with equally many steps. `not_reachable`, `access_denied`, `answer_unusable` and `certificate_changed` mean the same in every package.

## Writing and checking a package

`code/service.h` writes the answers in C. It is the same file in every package; the tests compare the copies. A package that names its address also takes `code/service_address.h`: `service_browser` returns the address only when a browser at home can surely open it, and `service_begin_at` starts the answer with it. One that names affected entries takes `code/service_affected.h`, which also shortens long lists until the answer fits. Each package checks its answers in its own test, with made-up data:

```ts
import { serviceProblems } from "../../../scripts/service.ts";

it("says how it is doing, in service 1", async () => {
  expect(serviceProblems("items", (await call("demo.service.items")).data, "demo")).toEqual([]);
});
```

`serviceProblems` names every problem at once, also an id that is there twice, among the affected entries too, and a reason without help.
