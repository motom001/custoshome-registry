# ESPHome

Damit kümmert sich dein Assistent um deine [ESPHome](https://esphome.io)-Geräte: welche offline sind oder ein Update offen haben, warum ein Sensor schweigt, was in einer Konfiguration steht. Er bearbeitet Konfigurationen und installiert Firmware. Jede Änderung zeigt zuerst eine Vorschau, mit dem Urteil von ESPHome über die neue Konfiguration, und wartet auf deine Bestätigung.

Das Paket spricht nur mit **deinem eigenen ESPHome** (dem Container `ghcr.io/esphome/esphome`, dessen Oberfläche ESPHome Device Builder heißt), nie mit einer Cloud und nie mit den Geräten selbst.

## Einrichten

Du brauchst **ESPHome 2026.12 oder neuer**. Öffne in CustosHome das Paket und trage ein:

| Einstellung               | Was                                                                                                                                           |
| ------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------- |
| Adresse von ESPHome       | die Adresse, unter der du ESPHome öffnest, z. B. `http://192.168.1.50:6052`                                                                   |
| Benutzername und Passwort | nur, wenn ESPHome eine Anmeldung verlangt (`ESPHOME_USERNAME` und `ESPHOME_PASSWORD` des Containers); CustosHome hält das Passwort versiegelt |

Erlaube danach in der Rechtematrix von CustosHome die Werkzeuge, die etwas ändern, wenn du sie möchtest. Anlegen, Ändern, Archivieren und das Ausführen von Firmware-Aufträgen sind eigene Rechte. Bei `https` mit selbst signiertem Zertifikat prüfst und bestätigst du den Fingerabdruck im Reiter „Einstellungen“ des Pakets.

## Werkzeuge

| Werkzeug                    | Was es tut                                                                                                   |
| --------------------------- | ------------------------------------------------------------------------------------------------------------ |
| `esphome.system.info`       | Version, Geräte online und offline, offene Updates, laufende Aufträge, Namen in `secrets.yaml`               |
| `esphome.devices.list`      | Geräte mit Zustand, Bereich, Adresse, Firmware und dem, was offen ist                                        |
| `esphome.devices.get`       | ein Gerät im Einzelnen, mit seinen letzten Firmware-Aufträgen                                                |
| `esphome.devices.logs`      | das Live-Protokoll für bis zu 20 Sekunden, nach Stufe und Tag                                                |
| `esphome.configs.read`      | eine Konfiguration oder eine frühere Version davon                                                           |
| `esphome.configs.history`   | die Versionen, die ESPHome aufhebt                                                                           |
| `esphome.configs.search`    | ein Text in allen Konfigurationen                                                                            |
| `esphome.configs.validate`  | Fehler und Warnungen von ESPHome zu einer gespeicherten Konfiguration                                        |
| `esphome.jobs.list`         | Firmware-Aufträge mit Zustand und Fehler                                                                     |
| `esphome.jobs.get`          | Fortschritt und letzte Zeilen eines Auftrags                                                                 |
| `esphome.catalog.search`    | Boards und Komponenten                                                                                       |
| `esphome.catalog.component` | die Felder einer Komponente                                                                                  |
| `esphome.configs.change`    | Konfigurationen bearbeiten, anlegen, benennen, archivieren und zurückholen, zu einer früheren Version zurück |
| `esphome.firmware.run`      | bauen, installieren (auch auf mehreren Geräten), abbrechen, aufräumen, ein wartendes Update verwerfen        |

## Gut zu wissen

- **Passwörter und Schlüssel bleiben verborgen.** Steht eines offen in einer Konfiguration, sieht der Assistent `<hidden>`, auch in Protokollen, Suchergebnissen und Vorschauen. `secrets.yaml` wird nie gelesen, nur die Namen darin. Das Paket erkennt Geheimnisse am Namen des Feldes und an ihrer Form; eines an ungewöhnlicher Stelle, etwa in einem Kommentar ohne Feldnamen, kann durchrutschen. Am sichersten steht es in `secrets.yaml`.
- **Speichern ist nicht Installieren.** Eine geänderte Konfiguration kommt erst mit einer Installation auf das Gerät. Eine Konfiguration mit Fehlern wird nie installiert.
- **Eine Installation lässt sich nicht über Funk zurücknehmen,** wenn die neue Firmware das WLAN verliert; dann hilft nur ein Kabel. Ein Gerät, das offline ist, bekommt das Update, wenn es zurück ist.
- **ESPHome hebt frühere Versionen** der Konfigurationen auf, solange sein Versionsverlauf an ist (das ist er, wenn du ihn nicht abgeschaltet hast).
- **Nicht möglich** mit dem Paket: die erste Installation auf einem neuen Gerät (braucht ein Kabel), `secrets.yaml` ändern, den Hostnamen ändern, endgültig löschen, neu gefundene Geräte übernehmen. Das machst du in ESPHome.
- Um Lampen zu schalten oder Sensoren zu lesen, nimm das Paket des Systems, an das die Geräte melden, etwa Home Assistant.
- Geprüft mit ESPHome 2026.12.2 (Device Builder 1.30.2).
