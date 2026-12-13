# Philips Hue

Lässt deinen Assistenten dein Philips-Hue-System lesen: welche Räume und Zonen es gibt, welche Lampen an sind und wie hell, ob ein Bewegungsmelder jemanden gesehen hat, ob ein Türkontakt offen ist, welche Batterien schwach werden, welche Szenen und Automationen es gibt. Es ändert nichts: Jedes Werkzeug liest nur.

Das Paket spricht mit der **Hue Bridge im Heimnetz**, über ihre lokale CLIP-API v2, mit einem Anwendungsschlüssel. Nichts geht über die Cloud von Signify, und ein Hue-Konto ist nicht nötig.

Es braucht eine Hue Bridge der zweiten Generation (die eckige) oder neuer mit aktueller Software. Die erste, runde Bridge spricht die CLIP-API v2 nicht.

## Einrichten

Die Bridge spricht nur HTTPS, mit einem eigenen Zertifikat, das keine öffentliche Stelle signiert hat. Du erzeugst einmal mit dem Link-Button einen Anwendungsschlüssel und vertraust dann in CustosHome dem Zertifikat der Bridge.

### 1. Adresse der Bridge finden

In der Hue-App zeigt **Einstellungen → Bridges → ⓘ** neben deiner Bridge ihre IP-Adresse, zum Beispiel `192.168.1.40`. Dein Router listet sie auch. Gib der Bridge im Router eine feste Adresse, damit sie gleich bleibt.

### 2. Anwendungsschlüssel erzeugen

Hue kennt keine Schlüssel, die nur lesen dürfen: Ein Anwendungsschlüssel darf alles, was eine App darf. Das Paket selbst liest immer nur (es sendet nichts als `GET`), und CustosHome hält den Schlüssel versiegelt.

**Im Browser:** Öffne `https://192.168.1.40/debug/clip.html` (deine Adresse), nimm die Warnung zum Zertifikat für diese Seite an, dann:

1. URL: `/api`
2. Message body: `{"devicetype":"custoshome#gateway"}`
3. Drück den runden **Link-Button** oben auf der Bridge.
4. Klick innerhalb von 30 Sekunden auf **POST**.

**Oder in einem Terminal** eines Rechners im Heimnetz, dasselbe in einer Zeile (`-k` lässt curl das eigene Zertifikat der Bridge für diesen einen Aufruf annehmen):

```sh
curl -k -X POST https://192.168.1.40/api -d '{"devicetype":"custoshome#gateway"}'
```

Ohne Knopfdruck antwortet die Bridge `"link button not pressed"`: Drück ihn und schick es noch einmal. Mit Knopfdruck steht in der Antwort `"username": "…"`, eine lange Folge aus Buchstaben und Ziffern. **Das ist der Anwendungsschlüssel.** Kopier ihn einmal; heb ihn nirgends sonst auf.

### 3. In CustosHome eintragen

Öffne das Paket in CustosHome, Reiter **Einstellungen**:

| Einstellung            | Was                                                                         |
| ---------------------- | --------------------------------------------------------------------------- |
| Adresse der Hue Bridge | `https://` und die Adresse aus Schritt 1, z. B. `https://192.168.1.40`      |
| Anwendungsschlüssel    | der `username` aus Schritt 2; von CustosHome versiegelt, der KI nie gezeigt |

### 4. Dem Zertifikat vertrauen

Nach dem Speichern zeigt der Reiter Einstellungen das Zertifikat der Bridge mit seinem SHA-256-Fingerabdruck. Sein Name (CN) ist die ID deiner Bridge, die die Hue-App unter **Einstellungen → Bridges → ⓘ** zeigt. Zum Vergleich des Fingerabdrucks auf einem Rechner im Heimnetz:

```sh
openssl s_client -connect 192.168.1.40:443 </dev/null 2>/dev/null | openssl x509 -noout -fingerprint -sha256
```

Stimmt er überein, vertrau ihm. Ab dann nimmt CustosHome unter dieser Adresse genau dieses Zertifikat an. Zeigt die Bridge einmal ein anderes (zurückgesetzt, ersetzt oder jemand dazwischen), halten alle Werkzeuge an und sagen es, bis du das neue geprüft und ihm vertraut hast.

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
