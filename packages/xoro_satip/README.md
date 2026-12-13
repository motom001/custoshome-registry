# Xoro SAT>IP Server

Lets your assistant read your Xoro SAT>IP Server 8100: which of its eight tuners are in use, for which client, on which transponder, with which signal level and quality, and how the server itself is doing. It changes nothing: every tool only reads.

The Xoro has no documented API. The package asks for the same status the **web interface** of the Xoro loads every few seconds (`POST /cgi-bin/index.cgi` with `cmd=basic_info`), in the home network. If the Xoro wants a login first, the package signs in like the web interface does (`POST /cgi-bin/login.cgi`) and asks again; CustosHome keeps the session cookie of the Xoro for that one call only, the package never sees it. It sends no other command, so it cannot change a setting, start an update or reboot the server.

## Setting up

In CustosHome, open the package and set:

| Setting             | What                                                                                    |
| ------------------- | --------------------------------------------------------------------------------------- |
| Address of the Xoro | the local address of its web interface, e.g. `http://192.168.1.60`                      |
| User name           | the user of the web interface, usually `admin`; empty if the status comes without login |
| Password            | its password; CustosHome keeps it sealed, the assistant never sees it                   |

The address may be `https` too, for example a name on a reverse proxy; CustosHome then shows the certificate to confirm once. If the proxy asks for its own login, the package sends the proxy user with every request, and the Xoro login on top where the Xoro wants it. The local address is simpler and keeps the Xoro off the proxy.

## Security note

The Xoro protects its web interface with a login, but not all of it: `/cgi-bin/gmi.cgi` answers **without a login** (seen with firmware 2.2.21, web interface 4.0.12). Through it the web interface reads and changes settings, among them the server name and a **reset to factory settings with reboot**. Anyone who can reach the Xoro can send those commands.

- Keep the Xoro in a separate network (VLAN) or behind a firewall rule that lets only the SAT>IP clients, TVHeadend and CustosHome reach it.
- If it sits behind a reverse proxy, let the proxy pass only `/cgi-bin/index.cgi`, `/cgi-bin/login.cgi` and what the web interface needs, never `/cgi-bin/gmi.cgi` from outside.
- This package never calls `gmi.cgi`; its tests check that.

What answers without a login, as tested on a Xoro with web interface 4.0.12 (build 2017): `/cgi-bin/gmi.cgi` (settings, factory reset) and the version files `/gmi_sw_ver.txt`, `/gmi_hw_ver.txt`, `/gmi_build_ts.txt`. Everything else on `/cgi-bin/index.cgi` (status, tuners, channel list, pages) shows the login page until one has signed in.

The web interface knows only one user, the admin. Use a long password and keep the Xoro out of reach from the internet.

## Tools

| Tool                     | What it answers                                                                                                                        |
| ------------------------ | -------------------------------------------------------------------------------------------------------------------------------------- |
| `xoro_satip.tuners.list` | tuners in use with client, transponder (frequency, polarisation, symbol rate), standard, level, quality, PIDs; `all` for idle ones too |
| `xoro_satip.system.info` | name, firmware, hardware, tuners in use, clients, memory, uptime                                                                       |

Level (dBm) and quality (%) are computed the way the web interface shows them. If TVHeadend uses the Xoro, the TVHeadend package shows the same tuners from its side, with its own signal and error counters.
