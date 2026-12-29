# go2rtc

Lets your assistant look after the camera streams of [go2rtc](https://go2rtc.org): which cameras there are, who is watching, why a picture stays black. It adds and changes streams, keeps them connected, says something on the speaker of a camera and restarts go2rtc. Every change shows a preview first and waits for your confirmation.

The package talks only to **your own go2rtc**, through its HTTP API, never through a cloud.

## Setting up

In CustosHome open the package and set:

| Setting                  | What                                                                                               |
| ------------------------ | -------------------------------------------------------------------------------------------------- |
| Address of go2rtc        | the address of its web interface, e.g. `http://192.168.1.3:1984`; with `base_path`, if you set one |
| User name, password      | only when go2rtc asks for a sign-in (`username` and `password` under `api` in `go2rtc.yaml`)       |
| User name of the cameras | only for adding cameras, see below                                                                 |
| Password of the cameras  | only for adding cameras; CustosHome keeps it sealed, the assistant never sees it                   |

go2rtc has no users with fewer rights: whoever reaches its API may do everything. Set a sign-in there, and allow the tools that change something in the rights matrix of CustosHome only if you want them. Creating, changing, removing and switching are separate rights.

## Tools

| Tool                    | What it does                                                                                         |
| ----------------------- | ---------------------------------------------------------------------------------------------------- |
| `go2rtc.system.info`    | version, number of streams, how many run, how many watch                                             |
| `go2rtc.streams.list`   | streams with source, state and viewers                                                               |
| `go2rtc.streams.get`    | one stream: sources, codecs, data, viewers, addresses to watch it; on request tries the camera       |
| `go2rtc.cameras.find`   | cameras in the network of go2rtc (ONVIF, HomeKit, DVRIP), or the streams of one camera through ONVIF |
| `go2rtc.log.list`       | the log, newest first                                                                                |
| `go2rtc.streams.change` | adds a stream, replaces its sources, removes it                                                      |
| `go2rtc.streams.keep`   | keeps a stream connected, so that the picture is there at once, or ends that                         |
| `go2rtc.streams.play`   | says a text or plays a sound file on the speaker of a camera, or stops it                            |
| `go2rtc.app.restart`    | restarts go2rtc                                                                                      |

## Passwords of the cameras

- **What is there stays hidden.** Sign-ins, passwords, keys, headers and commands in sources and in the log show as `***` or not at all. The package never reads the configuration file.
- **New cameras:** the assistant writes `rtsp://{user}:{password}@192.168.1.20/stream1`, and the package puts in the sign-in from its settings. It does so only for cameras in the home network (private IPv4 addresses, `fd…`, names such as `camera.local`). A source with a password written out is refused.
- **Cameras with different passwords:** add one connection to the same go2rtc for each sign-in.
- **Changing a stream replaces all its sources.** A hidden password cannot be taken over, so the camera's sign-in has to be in the settings.
- go2rtc itself keeps the sources, passwords included, in its `go2rtc.yaml`.

## Good to know

- **Not possible on purpose:** sources that run a command on the server (`exec`, `echo`, `expr`), files and devices of the server, FFmpeg options beyond the usual ones, editing the configuration, sending streams to the internet (publish, WebTorrent) and pairing HomeKit cameras.
- **Pictures** do not come through the package; the assistant gets the address where you can watch.
- **Idle is normal:** go2rtc connects to a camera only while somebody watches.
- **Finding cameras** works only in the network go2rtc is in; in Docker that needs `network_mode: host`.
- **The voice** built into go2rtc (flite) speaks English. For other languages play a sound file.
- Checked with go2rtc 1.11.0.
