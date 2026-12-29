# AdGuard Home Sync

[AdGuard Home Sync](https://github.com/bakito/adguardhome-sync) copies the settings of one AdGuard Home (the origin) to others (the replicas). This package lets your assistant see whether that still works: are all of them reachable, is protection on everywhere, when did the last sync run and what went wrong. After you confirmed it, it starts a sync right away, for example after you changed a rule on the origin.

The package talks to AdGuard Home Sync **in the home network**, through the HTTP API of its web interface. Nothing goes through a cloud. To read or check AdGuard Home itself, use the package `adguard_home`.

## Setting up

1. In AdGuard Home Sync, set `API_USERNAME` and `API_PASSWORD` (or `api.username` and `api.password` in its file) and restart it. Without them older versions let everybody in the home network start a sync, and newer ones offer no API at all.
2. If you want the numbers too, set `API_METRICS_ENABLED=true`.
3. In CustosHome, open the package and set:

| Setting                      | What                                                                                 |
| ---------------------------- | ------------------------------------------------------------------------------------ |
| Address of AdGuard Home Sync | the address of its web interface with port, e.g. `http://192.168.1.4:8080`           |
| User name                    | the value of `API_USERNAME`; leave empty only if none is set                         |
| Password                     | the value of `API_PASSWORD`; CustosHome keeps it sealed, the assistant never sees it |

With `https` and a self-signed certificate, check and trust its fingerprint in the Settings tab of the package.

## Tools

| Tool                           | What it does                                                                                                  |
| ------------------------------ | ------------------------------------------------------------------------------------------------------------- |
| `adguard_home_sync.status.get` | origin and replicas, reachable, protection on or off, a sync running, the last sync of each replica, versions |
| `adguard_home_sync.stats.get`  | queries, blocked queries and answer time per AdGuard Home, result and duration of the last sync               |
| `adguard_home_sync.logs.list`  | what the syncs changed, warnings and errors; filter by `level` and `search`                                   |
| `adguard_home_sync.sync.run`   | copies the settings of the origin to all replicas now, and says how it went (right: execute)                  |
| `adguard_home_sync.logs.clear` | clears the log of the web interface (right: delete)                                                           |

The last two change something: each shows a preview first and waits for your confirmation. A sync overwrites what differs on the replicas and removes what the origin does not have, as far as AdGuard Home Sync is set to copy it.

## Good to know

- AdGuard Home Sync keeps the last 50 entries of its log. With many replicas, or after a restart, the last sync may not be in it any more.
- A sync that takes longer than 30 seconds goes on by itself; the answer then says so, and `status.get` shows the result.
- What is copied, the schedule and the list of replicas stand in the file or the environment variables of AdGuard Home Sync. Its API can neither show nor change them, so the package cannot either.
- Debug entries of the log may hold settings, so the package leaves them out.
