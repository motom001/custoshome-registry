# Reolink cameras

Lets your assistant read your Reolink cameras, NVR or Home Hub: whether a camera sees a person right now, which recordings there are today and what triggered them, whether the SD card is full, which camera is offline, and the stream addresses for go2rtc. It changes nothing and shows **no pictures and no video**: every tool only reads, and the package only sends `Login`, `Logout`, `Search` and a fixed list of `Get…` commands.

The package talks to the device **in the home network**, through its local HTTP API (`/cgi-bin/api.cgi`). Nothing goes through the Reolink cloud. Each call signs in, asks, and signs out again, so it never keeps one of the device's few sessions.

## Privacy

Cameras see people, and not only the people who set them up. This package therefore:

- returns **text only**: times, lengths, sizes, triggers and states, never a snapshot, a frame or a stream;
- shows stream addresses only with the placeholders `<user>` and `<password>`; the real ones stay sealed in CustosHome;
- opens no stream and downloads no recording;
- runs only for the people the owner allowed in the rights matrix, and every call is logged.

Snapshots for the assistant and a live view in the browser (WebRTC through go2rtc) may follow later, only when the owner switches them on per camera; see [custoshome#27](https://github.com/motom001/custoshome/issues/27).

## Setting up

1. **Add a user only for CustosHome**, in the Reolink app or web interface under Settings > User management (on an NVR on the NVR). Give it the level **guest** (in the app "user"), not admin: a guest may see the device, the detections and the recordings, but change nothing. `reolink.device.info` reminds you if the user is an admin.
2. Make sure HTTP or HTTPS is on under Network > Advanced > Port settings (newer firmware has HTTP off by default; then use `https://`).
3. In CustosHome, open the package and set:

| Setting                      | What                                                                                                       |
| ---------------------------- | ---------------------------------------------------------------------------------------------------------- |
| Address of the camera or NVR | the address of its web interface, e.g. `http://192.168.1.50` or `https://192.168.1.50`; port if not 80/443 |
| User name                    | the user from step 1                                                                                       |
| Password                     | the password of this user; CustosHome keeps it sealed, the assistant never sees it                         |

With `https`, the device shows a self-signed certificate: check and trust its fingerprint in the Settings tab of the package. The package reaches one address: an NVR or Home Hub brings all its channels with it; of several cameras without an NVR, it reads one for now.

## Tools

| Tool                      | What it answers                                                                                                     |
| ------------------------- | ------------------------------------------------------------------------------------------------------------------- |
| `reolink.device.info`     | model, camera, NVR or Home Hub, firmware, channels online, storage, time on the device, ports on and off            |
| `reolink.channels.list`   | channels with number, name, model, online or offline (a single camera has channel 0)                                |
| `reolink.detection.state` | motion right now, and person, vehicle, animal, face or package where the camera has AI detection                    |
| `reolink.recordings.list` | recordings of one day, newest first, with time, length, size and trigger; counts per trigger; days with recordings  |
| `reolink.storage.info`    | SD cards and hard disks with size, free space and state; recording on or off, overwrite when full                   |
| `reolink.streams.list`    | resolution, codec, frame and bit rate of main and sub stream, RTSP and FLV addresses, a `streams:` block for go2rtc |

The trigger of a recording (person, vehicle, animal, motion, timer, doorbell, package) is read from its file name. Reolink does not document it; the layout follows what the community found (ReolinkLinux wiki, reolink_aio). If a firmware names its files differently, the recordings are listed without trigger.

## Later: WebRTC with go2rtc

`reolink.streams.list` already prints the block go2rtc needs:

```yaml
streams:
  front_door:
    - rtsp://<user>:<password>@192.168.1.50:554/h265Preview_01_main
  front_door_sub:
    - rtsp://<user>:<password>@192.168.1.50:554/h264Preview_01_sub
```

go2rtc turns it into WebRTC for the browser; the H.264 sub stream plays everywhere, an H.265 main stream only in some browsers. A `go2rtc` package and a live view in the Workbench behind the CustosHome sign-in, with a right per camera, are sketched in [custoshome#27](https://github.com/motom001/custoshome/issues/27).
