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
