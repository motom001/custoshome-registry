# Homey

Lässt deinen Assistenten deinen Homey Pro oder Homey Self-Hosted Server lesen: welche Räume es gibt, welche Geräte an, offen oder nicht erreichbar sind, wie sich die Temperatur über den Tag entwickelt hat, welche Flows es gibt und was jeder Karte für Karte tut, Variablen, Benutzer und jedes Insights-Protokoll. Wo du es erlaubst, ändert es auch etwas: setzt einen Gerätewert, startet einen Flow oder eine Stimmung, benennt ein Gerät um oder verschiebt es in einen anderen Raum, setzt eine Variable, schaltet einen Flow an oder aus, bearbeitet oder legt einen Flow an. Jede Änderung zeigt zuerst, was passieren würde, vorher und nachher, und läuft erst, wenn du sie bestätigt hast.

Das Paket spricht mit Homey **im Heimnetz**, über seine lokale Web-API, mit einem API-Schlüssel. Nichts geht über die Cloud von Athom.

## Einrichten

1. Öffne die Homey-Web-App (my.homey.app), wähle deinen Homey, dann **Einstellungen → API-Schlüssel → Neuer API-Schlüssel**.
2. Gib ihm einen Namen wie „CustosHome“ und kreuze die Rechte für das an, was der Assistent darf. Zum Lesen: Geräte, Zonen, Flows, Stimmungen, Insights, Logik (Variablen), Benutzer, Apps und System ansehen (Bereiche `homey.*.readonly`). Nur für die Schreibwerkzeuge, die du erlaubst, kommen die passenden Rechte dazu:

   | Schreibwerkzeug         | Rechte                                                                              |
   | ----------------------- | ----------------------------------------------------------------------------------- |
   | `homey.devices.control` | Geräte steuern (`homey.device.control`), Flows starten, Stimmungen setzen           |
   | `homey.home.change`     | Geräte verwalten (`homey.device`), Logik verwalten (`homey.logic`)                  |
   | `homey.flows.change`    | Flows verwalten (`homey.flow`)                                                      |
   | `homey.api.change`      | das Recht dessen, was es ändert (Geräte, Flows, Logik, Zonen, Stimmungen, Insights) |

   Ein Recht, das aus bleibt, bleibt aus: Homey lehnt mit 403 ab, und das Paket sagt es.

3. Kopiere den Schlüssel einmal; Homey zeigt ihn nur jetzt.
4. Öffne in CustosHome das Paket und trag ein:

| Einstellung       | Was                                                                                                 |
| ----------------- | --------------------------------------------------------------------------------------------------- |
| Adresse von Homey | die lokale Adresse, z. B. `http://192.168.1.30`; in Docker geht eine IP-Adresse besser als `.local` |
| API-Schlüssel     | der Schlüssel aus Schritt 3; CustosHome hält ihn versiegelt, der Assistent sieht ihn nie            |

## Werkzeuge

Stufe 1 der Smart-Home-Werkzeuge von CustosHome ([docs/smart-home-tools.md](https://github.com/motom001/custoshome/blob/main/docs/smart-home-tools.md)): Gerätearten und Werte folgen Matter, so funktioniert dieselbe Frage für Homey und Home Assistant.

| Werkzeug                 | Was es beantwortet                                                                                                                                                                                                                      |
| ------------------------ | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `homey.rooms.list`       | Räume (Zonen), die Etage, auf der jeder liegt, wie viele Geräte                                                                                                                                                                         |
| `homey.devices.list`     | Geräte mit Raum, Art und Hauptwert; Filter nach `room`, `kind` oder Namensteil (`query`)                                                                                                                                                |
| `homey.devices.get`      | alle Werte eines Geräts mit Einheit und letzter Änderung; Werte ohne Matter-Namen unter „other“                                                                                                                                         |
| `homey.automations.list` | Flows und Advanced Flows mit Ordner, an oder aus; mit `flow` ein Flow mit jeder Karte (Wenn, Und, Dann, mit Verzögerungen), den Karten-IDs und Argumenten                                                                               |
| `homey.scenes.list`      | Stimmungen und ihre Räume                                                                                                                                                                                                               |
| `homey.history.get`      | wie sich ein Wert über die letzte Stunde, den Tag, die Woche oder den Monat entwickelt hat: niedrigster, höchster, Mittel, letzter; mit `log` jedes Insights-Protokoll                                                                  |
| `homey.system.info`      | Modell, Version, Laufzeit, wie viele Geräte nicht erreichbar sind                                                                                                                                                                       |
| `homey.home.read`        | ein Bereich (`area`): Variablen, Benutzer (zu Hause, weg, schläft), Insights-Protokolle, die Flow-Karten, die Homey anbietet (woraus ein neuer Flow gebaut wird), Flow-Ordner, Tags, Apps; oder `path`: jedes GET unter `/api/manager/` |

Schreibwerkzeuge, jedes aus, bis ein Admin es in den Rechten von CustosHome erlaubt, jedes mit Vorschau (vorher und nachher) und Bestätigung, jeder Aufruf im Protokoll:

| Werkzeug                | Was es ändert                                                                                                                                                                      |
| ----------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `homey.devices.control` | `device_set` einen Wert eines Geräts (an/aus, Helligkeit, Solltemperatur, Position …), `flow_start`, `mood_set`                                                                    |
| `homey.home.change`     | `device_rename`, `device_move` in einen anderen Raum, `variable_set` eine Logik-Variable                                                                                           |
| `homey.flows.change`    | `flow_on` / `flow_off`, `flow_update` (nur die genannten Felder: Name, Ordner, Karten), `flow_create`; Karten werden gegen das geprüft, was Homey anbietet; gelöscht wird hier nie |
| `homey.api.change`      | POST, PUT oder DELETE an die Web-API, nur für Geräte, Flows, Logik, Zonen, Stimmungen und Insights; nie Benutzer, System, Updates oder Apps                                        |

API-Schlüssel, Kennwörter, Tokens und E-Mail-Adressen erscheinen nie, auch nicht in Antworten von `path`.
