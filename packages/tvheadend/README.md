# TVHeadend

Lets your assistant read your TVHeadend server: which channels there are, what is on now, when a film comes, which recordings are planned, finished or failed, how good the signal of each tuner is and who is watching. It changes nothing: every tool only reads.

The package talks to TVHeadend **in the home network**, through its own HTTP API (the one of the web interface, port 9981). Nothing goes through a cloud. Tuners of a SAT>IP server (for example a Xoro SAT>IP Server 8100) that TVHeadend uses show up under `tvheadend.tuners.list` with signal, SNR and errors.

## Setting up

1. In TVHeadend, open **Configuration → Users → Passwords** and add a user, e.g. `custoshome`, with a long password.
2. Under **Configuration → Users → Access Entries**, add an entry for this user with **Web interface** and **Video recorder** (to see the recordings). Under **Change parameters**, select at least **Rights**: without it TVHeadend ignores the ticked rights and answers 403. Tick **Admin** only if the assistant should see tuners and who is watching: TVHeadend shows those to admins only. The package sends GET requests only, whatever the rights.
3. Under **Configuration → General → Base → HTTP Server Settings**, set **Authentication type** to **Both plain and digest**. The package cannot answer a digest challenge, so it signs in plainly; inside the home network that is the usual trade-off, and with an `https` address in front of TVHeadend the password is encrypted on the way.
4. In CustosHome, open the package and set:

| Setting              | What                                                                                                   |
| -------------------- | ------------------------------------------------------------------------------------------------------ |
| Address of TVHeadend | the local address with port, e.g. `http://192.168.1.40:9981`; inside Docker better an IP than `.local` |
| User name            | the user from step 1; empty if an access entry lets the address of CustosHome in without a password    |
| Password             | the password from step 1; CustosHome keeps it sealed, the assistant never sees it                      |

## Tools

Times go out in UTC; the assistant turns them into your local time.

| Tool                        | What it answers                                                                          |
| --------------------------- | ---------------------------------------------------------------------------------------- |
| `tvheadend.channels.list`   | channels with number, on or off; filter by part of the name (`query`)                    |
| `tvheadend.epg.now`         | what runs now on every channel, or on one (`channel`)                                    |
| `tvheadend.epg.search`      | coming programmes by `title` and/or `channel`, up to `limit` (20)                        |
| `tvheadend.recordings.list` | `upcoming`, `finished` or `failed` recordings with channel, start, state and size        |
| `tvheadend.tuners.list`     | each tuner with what it receives, signal, SNR, bitrate and errors (admin user)           |
| `tvheadend.clients.list`    | running streams and recordings with client, user, channel, state and errors (admin user) |
| `tvheadend.system.info`     | name and version, how many recordings are planned and failed, tuners in use              |

Planning and cancelling recordings follow as level 2, each with a preview and a confirmation.
