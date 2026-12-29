# Philips Hue

Lässt deinen Assistenten dein Philips-Hue-System lesen: welche Räume und Zonen es gibt, welche Lampen an sind und wie hell, ob ein Bewegungsmelder jemanden gesehen hat, ob ein Türkontakt offen ist, welche Batterien schwach werden, welche Szenen und Automationen es gibt. Es ändert nichts: Jedes Werkzeug liest nur.

Das Paket spricht mit der **Hue Bridge im Heimnetz**, über ihre lokale CLIP-API v2, mit einem Anwendungsschlüssel. Nichts geht über die Cloud von Signify, und ein Hue-Konto ist nicht nötig.

Es braucht eine Hue Bridge der zweiten Generation (die eckige) oder neuer mit aktueller Software. Die erste, runde Bridge spricht die CLIP-API v2 nicht.

## Einrichten

1. Lies in der Hue-App unter **Einstellungen → Bridges → ⓘ** neben deiner Bridge ihre IP-Adresse ab, zum Beispiel `192.168.1.40`. Gib ihr im Router eine feste Adresse, damit sie gleich bleibt.
2. Trag die Adresse in CustosHome bei der Verbindung ein und klick auf **Verbinden**.
3. Drück den runden Knopf oben auf der Bridge und klick auf **Habe ich gemacht**.

Fertig: CustosHome holt sich den Schlüssel selbst, speichert ihn versiegelt und probiert die Verbindung aus. Kam der Knopfdruck nicht an, sagt die Seite es, und du drückst ihn einfach noch einmal.

**Das Zertifikat prüft CustosHome mit.** Die Bridge spricht nur HTTPS, mit einem Zertifikat, das Philips Hue unterschrieben hat. CustosHome prüft diese Unterschrift und nimmt unter dieser Adresse danach nur noch genau dieses Zertifikat an. Fehlt die Unterschrift (manche ältere Bridge), zeigt die Seite die Nummer der Bridge und fragt, ob es deine ist. Vergleich sie dann mit der ID in der Hue-App. Zeigt die Bridge später ein anderes Zertifikat (zurückgesetzt, ersetzt oder jemand dazwischen), halten alle Werkzeuge an, bis du neu verbindest.

Hue kennt keine Schlüssel, die nur lesen dürfen: Ein Schlüssel darf alles, was eine App darf. Das Paket selbst liest nur, und der KI wird der Schlüssel nie gezeigt.

**Von Hand** geht es weiterhin: Wer schon einen Anwendungsschlüssel hat, klappt „Adresse und Schlüssel von Hand eintragen“ auf, trägt beides ein (die Adresse mit `https://`) und vertraut dort dem Zertifikat.

## Werkzeuge

Stufe 1 der Smart-Home-Werkzeuge von CustosHome ([docs/smart-home-tools.md](https://github.com/motom001/custoshome/blob/main/docs/smart-home-tools.md)): Gerätearten und Werte folgen Matter, so funktioniert dieselbe Frage für Hue, Homey und Home Assistant.

| Werkzeug               | Was es beantwortet                                                                                      |
| ---------------------- | ------------------------------------------------------------------------------------------------------- |
| `hue.rooms.list`       | Räume und Zonen, wie viele Geräte jeweils darin sind, wie viele ihrer Lampen an sind                    |
| `hue.devices.list`     | Geräte mit Raum, Art und Hauptwert; Filter nach `room` (auch eine Zone), `kind` oder Name (`query`)     |
| `hue.devices.get`      | alle Werte eines Geräts in Standardeinheiten, mit der letzten Änderung jedes Sensorwerts                |
| `hue.automations.list` | Automationen der Hue-App (Aufwachen, Schlafengehen, Timer …), ihre Art, an oder aus                     |
| `hue.scenes.list`      | Szenen und Smart Scenes mit ihrem Raum oder ihrer Zone, welche aktiv sind                               |
| `hue.system.info`      | Modell und Software der Bridge, wie viele Geräte nicht erreichbar sind, wie viele auf ein Update warten |

So bildet sich Hue auf den Standard ab:

| Hue                                                              | Standard                                                   |
| ---------------------------------------------------------------- | ---------------------------------------------------------- |
| Lampe mit Farbe / dimmbar / nur an-aus                           | `color_light` / `dimmable_light` / `light`                 |
| Smart Plug                                                       | `plug`                                                     |
| Dimmschalter, Tap Dial, Smart Button, Wandschalter-Modul         | `switch`                                                   |
| Secure-Kontaktsensor                                             | `contact_sensor`                                           |
| Bewegungsmelder, Kamera mit Bewegung                             | `occupancy_sensor`                                         |
| Helligkeit 0–100                                                 | `level` in %                                               |
| Mirek                                                            | `color_temperature` in K                                   |
| CIE-xy-Farbe                                                     | `hue` in °, `saturation` in %                              |
| Lichtstärke (10000 · log10 Lux + 1)                              | `illuminance` in lx                                        |
| Bewegung, Temperatur, Kontakt, Batterie                          | `occupancy`, `temperature` °C, `contact_open`, `battery` % |
| Manipulation, Tastenereignisse, Effekte, Zigbee-Zustand, Updates | unter `other` mit dem Namen von Hue                        |

Hue kennt keine Etagen: Eine Zone wie „Erdgeschoss“ steht dafür, und der Filter `room` findet sie. Die Bridge speichert keinen Verlauf von Werten, deshalb gibt es kein `history.get`; `devices.get` zeigt, wann sich jeder Sensorwert zuletzt geändert hat. Lampen schalten und Szenen starten folgen als Stufe 2, jeweils mit Vorschau und Bestätigung.
