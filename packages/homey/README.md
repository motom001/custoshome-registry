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

## Deutsch

Lässt deinen Assistenten deinen Homey Pro lesen: welche Räume es gibt, welche Geräte an, offen oder nicht erreichbar sind, wie sich die Temperatur über den Tag entwickelt hat, welche Flows und Stimmungen es gibt. Es ändert nichts: Jedes Werkzeug liest nur.

Das Paket spricht mit Homey **im Heimnetz**, über seine lokale Web-API, mit einem API-Schlüssel. Nichts geht über die Cloud von Athom.

**Einrichten:** In der Homey-Web-App (my.homey.app) deinen Homey wählen, **Einstellungen → API-Schlüssel → Neuer API-Schlüssel**. Einen Namen wie „CustosHome“ geben und **nur diese Leserechte** ankreuzen: Geräte ansehen, Zonen ansehen, Flows ansehen, Stimmungen ansehen, Insights ansehen, System ansehen. Alle Rechte, die etwas steuern oder ändern, bleiben aus. Den Schlüssel einmal kopieren, Homey zeigt ihn nur jetzt. In CustosHome beim Paket **Adresse von Homey** (z. B. `http://192.168.1.30`, in Docker besser eine IP-Adresse als `.local`) und **API-Schlüssel** eintragen; CustosHome hält ihn versiegelt, der Assistent sieht ihn nie.

**Werkzeuge** (Stufe 1 der Smart-Home-Werkzeuge, Gerätearten und Werte nach Matter): Räume auflisten, Geräte auflisten (Filter Raum, Art, Namensteil), Gerät anzeigen, Flows auflisten, Stimmungen auflisten, Verlauf eines Werts lesen (Stunde, Tag, Woche, Monat), Homey-Überblick. Geräte schalten, Flows und Stimmungen starten folgen als Stufe 2, jeweils mit Vorschau und Bestätigung.
