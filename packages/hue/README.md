# Philips Hue

Lets your assistant read your Philips Hue system: which rooms and zones there are, which lights are on and how bright, whether a motion sensor saw someone, whether a door contact is open, which batteries run low, which scenes and automations exist. It changes nothing: every tool only reads.

The package talks to the **Hue Bridge in the home network**, through its local CLIP API v2, with an application key. Nothing goes through the cloud of Signify, and no Hue account is needed.

It needs a Hue Bridge of the second generation (the square one) or newer with current software. The first, round bridge does not speak the CLIP API v2.

## Setting up

The bridge speaks HTTPS only, with a certificate of its own that no public authority signed. You create an application key once with the link button, then trust the bridge's certificate in CustosHome.

### 1. Find the address of the bridge

In the Hue app: **Settings → Bridges → ⓘ** next to your bridge shows its IP address, for example `192.168.1.40`. Your router lists it too. Give the bridge a fixed address in your router, so it stays the same.

### 2. Create the application key

Hue has no keys that may only read: an application key may do everything an app may. The package itself only ever reads (it sends nothing but `GET`), and CustosHome keeps the key sealed.

**In the browser:** open `https://192.168.1.40/debug/clip.html` (your address), accept the warning about the certificate for this page, then:

1. URL: `/api`
2. Message body: `{"devicetype":"custoshome#gateway"}`
3. Press the round **link button** on top of the bridge.
4. Within 30 seconds, click **POST**.

**Or in a terminal** of a computer in the home network, the same in one line (`-k` lets curl accept the bridge's own certificate for this one call):

```sh
curl -k -X POST https://192.168.1.40/api -d '{"devicetype":"custoshome#gateway"}'
```

Without the button the bridge answers `"link button not pressed"`: press it and send again. With it, the answer holds `"username": "…"`, a long string of letters and digits. **That is the application key.** Copy it once; keep it nowhere else.

### 3. Enter it in CustosHome

Open the package in CustosHome, tab **Settings**:

| Setting                   | What                                                                    |
| ------------------------- | ----------------------------------------------------------------------- |
| Address of the Hue Bridge | `https://` and the address from step 1, e.g. `https://192.168.1.40`     |
| Application key           | the `username` from step 2; sealed by CustosHome, never shown to the AI |

### 4. Trust the certificate

After saving, the Settings tab shows the certificate of the bridge with its SHA-256 fingerprint. Its name (CN) is the ID of your bridge, which the Hue app shows under **Settings → Bridges → ⓘ**. To compare the fingerprint, run on a computer in the home network:

```sh
openssl s_client -connect 192.168.1.40:443 </dev/null 2>/dev/null | openssl x509 -noout -fingerprint -sha256
```

If it is the same, trust it. From then on CustosHome accepts exactly this certificate at this address. Should the bridge ever show another one (reset, replaced, or someone in between), every tool stops and says so until you check and trust the new one.

## Tools

Level 1 of the smart home tools of CustosHome ([docs/smart-home-tools.md](https://github.com/motom001/custoshome/blob/main/docs/smart-home-tools.md)): kinds of device and values follow Matter, so the same question works for Hue, Homey and Home Assistant.

| Tool                   | What it answers                                                                                   |
| ---------------------- | ------------------------------------------------------------------------------------------------- |
| `hue.rooms.list`       | rooms and zones, how many devices each holds, how many of its lights are on                       |
| `hue.devices.list`     | devices with room, kind and main value; filter by `room` (also a zone), `kind` or name (`query`)  |
| `hue.devices.get`      | all values of one device in standard units, with the last change of each sensor value             |
| `hue.automations.list` | automations of the Hue app (wake up, go to sleep, timers …), their kind, on or off                |
| `hue.scenes.list`      | scenes and smart scenes with their room or zone, which are active                                 |
| `hue.system.info`      | model and software of the bridge, how many devices are not reachable, how many wait for an update |

How Hue maps onto the standard:

| Hue                                                   | Standard                                                   |
| ----------------------------------------------------- | ---------------------------------------------------------- |
| light with colour / with dimming / on-off only        | `color_light` / `dimmable_light` / `light`                 |
| smart plug                                            | `plug`                                                     |
| dimmer switch, tap dial, smart button, wall module    | `switch`                                                   |
| secure contact sensor                                 | `contact_sensor`                                           |
| motion sensor, camera with motion                     | `occupancy_sensor`                                         |
| brightness 0–100                                      | `level` in %                                               |
| mirek                                                 | `color_temperature` in K                                   |
| CIE xy colour                                         | `hue` in °, `saturation` in %                              |
| light level (10000 · log10 lux + 1)                   | `illuminance` in lx                                        |
| motion, temperature, contact, battery                 | `occupancy`, `temperature` °C, `contact_open`, `battery` % |
| tamper, button events, effects, Zigbee state, updates | under `other` with Hue's name                              |

Hue has no floors: a zone such as "Ground floor" stands in, and the `room` filter finds it. The bridge keeps no history of values, so there is no `history.get`; `devices.get` shows when each sensor value last changed. Switching lights and starting scenes follow as level 2, each with a preview and a confirmation.

## Deutsch

Lässt deinen Assistenten dein Philips-Hue-System lesen: welche Räume und Zonen es gibt, welche Lampen an sind und wie hell, ob ein Bewegungsmelder jemanden gesehen hat, ob ein Türkontakt offen ist, welche Batterien schwach werden, welche Szenen und Automationen es gibt. Es ändert nichts: Jedes Werkzeug liest nur.

Das Paket spricht mit der **Hue Bridge im Heimnetz**, über ihre lokale CLIP-API v2, mit einem Anwendungsschlüssel. Nichts geht über die Cloud von Signify, ein Hue-Konto ist nicht nötig. Es braucht eine Hue Bridge der zweiten Generation (die eckige) oder neuer mit aktueller Software.

**Einrichten:**

1. **Adresse finden:** In der Hue-App unter **Einstellungen → Bridges → ⓘ** neben deiner Bridge steht ihre IP-Adresse, z. B. `192.168.1.40`. Gib ihr im Router eine feste Adresse.
2. **Anwendungsschlüssel erzeugen:** Hue kennt keine Schlüssel, die nur lesen dürfen; das Paket selbst liest aber nur (es sendet nur `GET`), und CustosHome hält den Schlüssel versiegelt. Im Browser `https://192.168.1.40/debug/clip.html` öffnen (deine Adresse), die Zertifikatswarnung für diese Seite annehmen, bei URL `/api` und als Message body `{"devicetype":"custoshome#gateway"}` eintragen, den runden **Link-Button** oben auf der Bridge drücken und innerhalb von 30 Sekunden **POST** klicken. Oder im Terminal: `curl -k -X POST https://192.168.1.40/api -d '{"devicetype":"custoshome#gateway"}'`. Ohne Knopfdruck antwortet die Bridge `"link button not pressed"`. Sonst steht in der Antwort `"username": "…"`: **Das ist der Anwendungsschlüssel.** Einmal kopieren und nirgends sonst aufheben.
3. **In CustosHome eintragen:** beim Paket im Reiter **Einstellungen** die **Adresse der Hue Bridge** (`https://192.168.1.40`) und den **Anwendungsschlüssel** eintragen; der Assistent sieht ihn nie.
4. **Zertifikat vertrauen:** Nach dem Speichern zeigt der Reiter das Zertifikat der Bridge mit seinem SHA-256-Fingerabdruck. Sein Name (CN) ist die ID deiner Bridge, die die Hue-App unter **Einstellungen → Bridges → ⓘ** zeigt. Zum Vergleich auf einem Rechner im Heimnetz: `openssl s_client -connect 192.168.1.40:443 </dev/null 2>/dev/null | openssl x509 -noout -fingerprint -sha256`. Stimmt er, vertrauen. Ab dann gilt genau dieses Zertifikat; zeigt die Bridge einmal ein anderes, halten alle Werkzeuge an, bis du das neue geprüft hast.

**Werkzeuge** (Stufe 1 der Smart-Home-Werkzeuge, Gerätearten und Werte nach Matter): Räume auflisten (Räume und Zonen), Geräte auflisten (Filter Raum oder Zone, Art, Namensteil), Gerät anzeigen, Automationen auflisten, Szenen auflisten, Hue-Bridge-Überblick. Hue kennt keine Etagen, eine Zone wie „Erdgeschoss“ steht dafür. Die Bridge speichert keinen Verlauf, deshalb gibt es kein `history.get`; `devices.get` zeigt, wann sich jeder Sensorwert zuletzt geändert hat. Lampen schalten und Szenen starten folgen als Stufe 2, jeweils mit Vorschau und Bestätigung.
