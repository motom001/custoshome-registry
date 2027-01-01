# Die gemeinsame Sprache `service`

[English](README.md) · **Deutsch**

Ein Paket kann sagen, wie es dem Dienst geht, den es anbindet: was es zu überwachen gibt, Zustand und Grund, die laufende Version, ein paar Zahlen und was hilft. Programme, die einen Haushalt überwachen, etwa DomusVigil, fragen CustosHome einmal und bekommen die Antwort jedes Pakets in einer Form ([ADR 0004 von CustosHome](https://github.com/motom001/custoshome/blob/main/docs/adr/0004-packages-say-how-their-service-is-doing.de.md)). [`1.json`](1.json) ist Fassung 1 dieser Form als JSON-Schema.

- **Eintrag** (`items`): `id`, `name`, `kind` (`container`, `device`, `app`, `repository`, `other`), `status` (`ok`, `degraded`, `down`, `unknown`), `reasons` (genau dann leer, wenn `ok`), `version` (oder null). Freiwillig: `reported` (das Update, das das System selbst meldet), `lookup` (wo man eine neuere Version nachsehen kann; das Paket tut es nicht), `image`, `labels`.
- **Etiketten** (`labels` an einem Eintrag, freiwillig): mit ihnen sagt eine App, wer sie ist, unter vollem Namen und unverändert: `de.basis-app.schema`, `de.basis-app.id`, `org.opencontainers.image.title`, `org.opencontainers.image.source` ([was sie bedeuten](https://github.com/motom001/basis-app/blob/main/docs/guides/container-labels.de.md)). Nur die gesetzten; das Feld fehlt, wenn keines gesetzt ist oder die Antwort damit zu groß würde. Nie ein anderes Etikett, denn Etiketten können Geheimnisse enthalten. Sie sind Text von Fremden: nur zum Anzeigen und Sortieren, nie für Rechte oder Vertrauen.
- **Messwert** (`sensors`): `id`, `item`, `name`, `name_de`, `value` (null, wenn er sich nicht lesen lässt), `unit`, freiwillig `normal` und `affected`.
- **Letzte Sicherung** (Messwert `<paket>:last_backup`, freiwillig): wann der Dienst zuletzt gesichert wurde, damit man es vor einem Update sieht. `item` ist die Anwendung selbst, `name` "Last backup", `name_de` "Letzte Sicherung", `unit` null. `value` ist die Zeit der letzten gelungenen Sicherung in UTC, etwa `2026-12-30T03:00:00Z`; Versuche zählen nicht. Null heißt hier, dass es noch keine Sicherung gibt; ein Paket, das es nicht herausfinden kann, lässt den Messwert weg.
- **Betroffene Einträge** (`affected` an einem Messwert, freiwillig): um wen es bei der Zahl geht, etwa die Geräte, die nicht antworten. Jeder hat `id` (von Antwort zu Antwort gleich) und `name`, freiwillig `detail` (kurz: Raum, Fehlertext, Version) und den Weg zu seiner Seite: `path` ab der Adresse des Systems oder `link` mit `https://`, wenn die Seite woanders liegt. Höchstens 100; `value` bleibt die ganze Zahl. Fehlt das Feld, kennt das Paket die Einträge nicht; eine leere Liste heißt, dass keiner betroffen ist. Keine Geheimnisse, keine Messwerte.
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

`code/service.h` schreibt die Antworten in C. Es ist in jedem Paket dieselbe Datei; die Tests vergleichen die Kopien. Ein Paket, das seine Adresse nennt, nimmt dazu `code/service_address.h`: `service_browser` gibt die Adresse nur zurück, wenn ein Browser zu Hause sie sicher öffnen kann, und `service_begin_at` beginnt die Antwort mit ihr. Eines, das betroffene Einträge nennt, nimmt `code/service_affected.h`; es kürzt auch lange Listen, bis die Antwort passt. Jedes Paket prüft seine Antworten in seinem eigenen Test, mit ausgedachten Daten:

```ts
import { serviceProblems } from "../../../scripts/service.ts";

it("says how it is doing, in service 1", async () => {
  expect(serviceProblems("items", (await call("demo.service.items")).data, "demo")).toEqual([]);
});
```

`serviceProblems` nennt alle Probleme auf einmal, auch eine doppelte Kennung, auch bei betroffenen Einträgen, und einen Grund ohne Hilfe.
