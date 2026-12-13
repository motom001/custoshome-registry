# Homey

Lässt deinen Assistenten deinen Homey Pro lesen: welche Räume es gibt, welche Geräte an, offen oder nicht erreichbar sind, wie sich die Temperatur über den Tag entwickelt hat, welche Flows und Stimmungen es gibt. Es ändert nichts: Jedes Werkzeug liest nur.

Das Paket spricht mit Homey **im Heimnetz**, über seine lokale Web-API, mit einem API-Schlüssel. Nichts geht über die Cloud von Athom.

## Einrichten

1. Öffne die Homey-Web-App (my.homey.app), wähle deinen Homey, dann **Einstellungen → API-Schlüssel → Neuer API-Schlüssel**.
2. Gib ihm einen Namen wie „CustosHome“ und kreuze **nur diese Leserechte** an: Geräte ansehen, Zonen ansehen, Flows ansehen, Stimmungen ansehen, Insights ansehen, System ansehen. Alle Rechte, die etwas steuern oder ändern, bleiben aus.
3. Kopiere den Schlüssel einmal; Homey zeigt ihn nur jetzt.
4. Öffne in CustosHome das Paket und trag ein:

| Einstellung       | Was                                                                                                 |
| ----------------- | --------------------------------------------------------------------------------------------------- |
| Adresse von Homey | die lokale Adresse, z. B. `http://192.168.1.30`; in Docker geht eine IP-Adresse besser als `.local` |
| API-Schlüssel     | der Schlüssel aus Schritt 3; CustosHome hält ihn versiegelt, der Assistent sieht ihn nie            |

## Werkzeuge

Stufe 1 der Smart-Home-Werkzeuge von CustosHome ([docs/smart-home-tools.md](https://github.com/motom001/custoshome/blob/main/docs/smart-home-tools.md)): Gerätearten und Werte folgen Matter, so funktioniert dieselbe Frage für Homey und Home Assistant.

| Werkzeug                 | Was es beantwortet                                                                                                                 |
| ------------------------ | ---------------------------------------------------------------------------------------------------------------------------------- |
| `homey.rooms.list`       | Räume (Zonen), die Etage, auf der jeder liegt, wie viele Geräte                                                                    |
| `homey.devices.list`     | Geräte mit Raum, Art und Hauptwert; Filter nach `room`, `kind` oder Namensteil (`query`)                                           |
| `homey.devices.get`      | alle Werte eines Geräts mit Einheit und letzter Änderung; Werte ohne Matter-Namen unter „other“                                    |
| `homey.automations.list` | Flows und Advanced Flows, an oder aus                                                                                              |
| `homey.scenes.list`      | Stimmungen und ihre Räume                                                                                                          |
| `homey.history.get`      | wie sich ein Wert über die letzte Stunde, den Tag, die Woche oder den Monat entwickelt hat: niedrigster, höchster, Mittel, letzter |
| `homey.system.info`      | Modell, Version, Laufzeit, wie viele Geräte nicht erreichbar sind                                                                  |

Geräte schalten, Flows und Stimmungen starten folgen als Stufe 2, jeweils mit Vorschau und Bestätigung.
