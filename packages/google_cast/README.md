# Google Cast

Lets your assistant read your Chromecast and your Android TV or Google TV: which app runs, what plays (title, series or artist, position), how loud it is, whether it is muted and whether the device is in standby. It changes nothing: every tool only reads.

The package speaks the **local Cast protocol** with the device in the home network (TLS on port 8009), the same way a phone finds out what a Chromecast plays. Nothing goes through a cloud of Google, and the device needs no pairing and no developer mode.

## Setting up

1. Find the IP address of the device, for example in your router, and give it a fixed address there.
2. In CustosHome, add one connection per device (the package has several instances), give it the name the assistant should use, such as "Living room TV", and set:

| Setting                    | What                                                        |
| -------------------------- | ----------------------------------------------------------- |
| Address of the Cast device | `https://<IP address>:8009`, e.g. `https://192.0.2.50:8009` |

The address starts with `https://` because Cast speaks TLS; there is no web page behind it. Android TV and Google TV answer only when Cast is built in (it is on almost all of them; on some it must be switched on under Settings, Apps, Google Cast or Chromecast built-in).

## Tools

| Tool                       | What it answers                                                                                                |
| -------------------------- | -------------------------------------------------------------------------------------------------------------- |
| `google_cast.devices.list` | the device: app, playing or paused, title, volume, standby or not reachable                                    |
| `google_cast.devices.get`  | the device in full: app and its status text, title, series or artist, position and length, volume, mute, input |
| `google_cast.system.info`  | whether the device answers                                                                                     |

Each device is an instance of the package, so each tool takes `instance`, the short name of the device, as soon as there is more than one; the assistant may be allowed some devices and not others (`google_cast.@living_room.devices.get`).

The data follow the smart home tools of CustosHome ([docs/smart-home-tools.md](https://github.com/motom001/custoshome/blob/main/docs/smart-home-tools.md)): kind `video_player`, `on_off` (only when the device says it is in standby or not), `level` (volume in %), `app` and `playback_state` (after the Matter clusters Application Launcher and Media Playback), the rest under `other`.

## What to know

- **On or off:** a Cast device tells "standby" only if it knows. A TV with Cast built in usually does; a Chromecast on HDMI knows only through HDMI-CEC. If it does not tell, the package says so instead of guessing. A TV that is fully off does not answer at all and shows as "not reachable".
- **Certificate:** Cast devices make a new self-signed certificate every few days, so it cannot be pinned. The connection is encrypted, but CustosHome cannot tell the device from another one at the same address in your home network. That is why the package only reads, and only talks to the addresses you confirmed.
- Volume, play and pause, and starting apps follow as level 2, each with a preview and a confirmation.

## Deutsch

Lässt deinen Assistenten deinen Chromecast und deinen Android-TV oder Google-TV lesen: welche App läuft, was spielt (Titel, Serie oder Interpret, Position), wie laut es ist, ob es stumm ist und ob das Gerät im Standby ist. Es ändert nichts: Jedes Werkzeug liest nur.

Das Paket spricht das **lokale Cast-Protokoll** mit dem Gerät im Heimnetz (TLS auf Port 8009), so wie ein Handy herausfindet, was ein Chromecast spielt. Nichts geht über eine Cloud von Google, und das Gerät braucht kein Koppeln und keinen Entwicklermodus.

**Einrichten:** Die IP-Adresse des Geräts herausfinden, etwa im Router, und ihm dort eine feste Adresse geben. In CustosHome für jedes Gerät eine eigene Verbindung anlegen (das Paket hat mehrere Instanzen), ihr den Namen geben, den der Assistent nutzen soll, etwa „Fernseher Wohnzimmer“, und **Adresse des Cast-Geräts** als `https://<IP-Adresse>:8009` eintragen (z. B. `https://192.0.2.50:8009`). Die Adresse beginnt mit `https://`, weil Cast TLS spricht; eine Webseite steckt nicht dahinter. Android TV und Google TV antworten nur mit eingebautem Cast (fast immer an; manchmal unter Einstellungen, Apps, Google Cast oder Chromecast built-in einzuschalten).

**Werkzeuge:** Cast-Geräte auflisten (App, spielt oder pausiert, Titel, Lautstärke, Standby oder nicht erreichbar), Cast-Gerät anzeigen (alles zum Gerät, mit Position und Länge, Stumm und Eingang), Cast-Überblick (ob das Gerät antwortet). Jedes Gerät ist eine Instanz des Pakets, deshalb nimmt jedes Werkzeug `instance`, den Kurznamen des Geräts, sobald es mehr als eines gibt; der Assistent kann einzelne Geräte erlaubt bekommen und andere nicht.

**Gut zu wissen:** Ob das Gerät an oder aus ist, sagt Cast nur als Standby, und nur wenn das Gerät es weiß; sonst sagt das Paket das, statt zu raten. Ein ganz ausgeschalteter Fernseher antwortet nicht und erscheint als „nicht erreichbar“. Cast-Geräte machen alle paar Tage ein neues selbst signiertes Zertifikat, das sich nicht festhalten lässt: Die Verbindung ist verschlüsselt, aber CustosHome kann das Gerät nicht von einem anderen unter derselben Adresse im Heimnetz unterscheiden. Deshalb liest das Paket nur, und nur an den Adressen, die du bestätigt hast. Lautstärke, Abspielen und Pause und Apps starten folgen als Stufe 2, jeweils mit Vorschau und Bestätigung.
