# AdGuard Home Sync

[AdGuard Home Sync](https://github.com/bakito/adguardhome-sync) copies the settings of one AdGuard Home (the origin) to others (the replicas). This package lets your assistant see whether that still works: are all of them reachable, is protection on everywhere, when did the last sync run and what went wrong. After you confirmed it, it starts a sync right away, for example after you changed a rule on the origin.

The package talks to AdGuard Home Sync **in the home network**, through the HTTP API of its web interface. Nothing goes through a cloud. To read or check AdGuard Home itself, use the package `adguard_home`.

## Setting up

1. In AdGuard Home Sync, set `API_USERNAME` and `API_PASSWORD` (or `api.username` and `api.password` in its file) and restart it. Without them older versions let everybody in the home network start a sync, and newer ones offer no API at all.
2. If you want the numbers too, set `API_METRICS_ENABLED=true`, or `api.metrics.enabled: true` in its file.
3. In CustosHome, open the package and set:

| Setting                      | What                                                                                 |
| ---------------------------- | ------------------------------------------------------------------------------------ |
| Address of AdGuard Home Sync | the address of its web interface with port, e.g. `http://192.168.1.4:8080`           |
| User name                    | the value of `API_USERNAME`; leave empty only if none is set                         |
| Password                     | the value of `API_PASSWORD`; CustosHome keeps it sealed, the assistant never sees it |

With `https` and a self-signed certificate, check and trust its fingerprint in the Settings tab of the package.

## Tools

| Tool                                | What it does                                                                                                               |
| ----------------------------------- | -------------------------------------------------------------------------------------------------------------------------- |
| `adguard_home_sync.status.get`      | origin and replicas, reachable, protection on or off, a sync running, the last sync of each replica, versions              |
| `adguard_home_sync.stats.get`       | queries, blocked queries and answer time of all AdGuard Home together and of each, upstreams, query types, last sync       |
| `adguard_home_sync.top.list`        | the most queried and most blocked domains, the clients and upstreams with the most queries, added up over all AdGuard Home |
| `adguard_home_sync.service.items`   | says whether AdGuard Home Sync and each AdGuard Home work, and why not                                                     |
| `adguard_home_sync.service.sensors` | gives the numbers below as measured values                                                                                 |
| `adguard_home_sync.logs.list`       | what the syncs changed, warnings and errors; filter by `level` and `search`                                                |
| `adguard_home_sync.sync.run`        | copies the settings of the origin to all replicas now, and says how it went (right: execute)                               |
| `adguard_home_sync.logs.clear`      | clears the log of the web interface (right: delete)                                                                        |

The last two change something: each shows a preview first and waits for your confirmation. A sync overwrites what differs on the replicas and removes what the origin does not have, as far as AdGuard Home Sync is set to copy it.

## Measured values

Programs that watch a home, such as DomusVigil, get these values and let you choose among them. Without the metrics (step 2) only the first two rows are there.

| For                                   | Values                                                                                                                                            |
| ------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------- |
| AdGuard Home Sync                     | a sync is running, servers that do not answer, servers with protection off, replicas whose last sync failed                                       |
| each server                           | answers, protection is on; for a replica also whether the last sync worked, when it ended and how long it took                                    |
| all servers together, and each server | queries, blocked queries, share of blocked queries, average time of an answer, queries handled by safe browsing, parental control and safe search |
| AdGuard Home Sync, with metrics       | syncs since it started                                                                                                                            |
| each server, with metrics             | share of the query types A, AAAA, CNAME, HTTPS, PTR and others; answer time and share of answers of its ten most used upstreams                   |

The average time of all servers counts each server by its queries. While one server does not answer, the values of all together are unknown, since a sum without it would look like a drop. The rankings are no measured values, because their entries change all the time; `top.list` reads them.

## Good to know

- AdGuard Home counts queries over the time set for its statistics. The sum of several servers fits together only when that time is the same on all of them.
- The query types come from the latest entries of the query log (10,000 unless set otherwise), not from the whole time of the statistics.
- When the last sync ended stands only in the log. If it is not in there any more, the value is unknown.
- AdGuard Home Sync keeps the last 50 entries of its log. With many replicas, or after a restart, the last sync may not be in it any more.
- A sync that takes longer than 30 seconds goes on by itself; the answer then says so, and `status.get` shows the result.
- What is copied, the schedule and the list of replicas stand in the file or the environment variables of AdGuard Home Sync. Its API can neither show nor change them, so the package cannot either.
- Debug entries of the log may hold settings, so the package leaves them out.
