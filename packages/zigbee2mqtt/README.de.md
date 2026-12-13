# Zigbee2MQTT

Lässt deinen Assistenten dein Zigbee-Netz in Zigbee2MQTT lesen: welche Geräte an, offen oder nicht erreichbar sind, was die Sensoren messen, welche Batterien schwach werden, welche Gruppen und Szenen es gibt. Es ändert nichts: Jedes Werkzeug liest nur.

Das Paket spricht mit Zigbee2MQTT **im Heimnetz**, über den WebSocket seines Frontends. Gleich nach dem Öffnen schickt Zigbee2MQTT, was es weiß (Bridge, Geräte, Gruppen, den letzten Zustand jedes Geräts); das Paket liest das einmal, schickt nichts und schließt wieder. Nichts geht über eine Cloud, und kein MQTT-Broker muss erreichbar sein.

## Einrichten

1. Das Frontend von Zigbee2MQTT muss an sein (`frontend: true` oder `frontend: { enabled: true }` in seiner `configuration.yaml`, Port 8080, wenn nicht geändert).
2. Hat das Frontend ein `auth_token`, halte es bereit.
3. Räume kommen aus den Anzeigenamen: Nenn ein Gerät `Küche/Deckenlampe` (die Topic-Konvention von Zigbee2MQTT), dann ist es im Raum „Küche“. Zigbee-Gruppen wirken im Filter ebenfalls als Räume.
4. Öffne in CustosHome das Paket und trag ein:

| Einstellung                       | Was                                                                                                         |
| --------------------------------- | ----------------------------------------------------------------------------------------------------------- |
| Adresse des Zigbee2MQTT-Frontends | z. B. `http://192.168.1.50:8080`; mit einer `base_url` diese anhängen, z. B. `http://192.168.1.50:8080/z2m` |
| Frontend-Token                    | das `auth_token` des Frontends, falls gesetzt; CustosHome hält es versiegelt, der Assistent sieht es nie    |

## Werkzeuge

Stufe 1 der Smart-Home-Werkzeuge von CustosHome ([docs/smart-home-tools.md](https://github.com/motom001/custoshome/blob/main/docs/smart-home-tools.md)): Gerätearten und Werte folgen Matter, so funktioniert dieselbe Frage für Zigbee2MQTT, Homey und Home Assistant.

| Werkzeug                   | Was es beantwortet                                                                                           |
| -------------------------- | ------------------------------------------------------------------------------------------------------------ |
| `zigbee2mqtt.rooms.list`   | Räume aus den Anzeigenamen mit der Zahl ihrer Geräte, und die Zigbee-Gruppen                                 |
| `zigbee2mqtt.devices.list` | Geräte mit Raum, Art und Hauptwert; Filter nach `room` (oder Gruppe), `kind` oder Namensteil (`query`)       |
| `zigbee2mqtt.devices.get`  | alle Werte eines Geräts mit Einheit, Modell und Hersteller, Gruppen, zuletzt gesehen; der Rest unter „other“ |
| `zigbee2mqtt.scenes.list`  | die in den Gruppen gespeicherten Szenen                                                                      |
| `zigbee2mqtt.system.info`  | Version, Bridge online, Koordinator und Kanal, nicht erreichbare Geräte, ob das Anlernen offen ist           |

Zigbee2MQTT speichert keine Automationen und keinen Verlauf, deshalb fehlen `automations.list` und `history.get` des Standards. Werte haben je eine Zeit: wann das Gerät zuletzt gesehen wurde (mit `last_seen` an in den Einstellungen von Zigbee2MQTT). Geräte schalten und Szenen abrufen folgen als Stufe 2, jeweils mit Vorschau und Bestätigung.
