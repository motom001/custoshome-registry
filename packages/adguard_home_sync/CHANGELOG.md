# Changelog

## 0.2.0

- New tools `service.items` and `service.sensors`: AdGuard Home Sync and each AdGuard Home behind it say how they are doing, and everything the metrics offer comes as measured values for programs that watch a home: the syncs, and queries, blocked queries, answer time, upstreams and query types, for each server and for all of them together.
- `adguard_home_sync.stats.get` also adds up all AdGuard Home and names upstreams and query types.
- New tool `adguard_home_sync.top.list`: the most queried and most blocked domains, the clients and the upstreams of all AdGuard Home in one ranking.

## 0.1.0

- First version: state of origin and replicas with the result of the last sync, the log and the numbers of AdGuard Home Sync; starting a sync and clearing the log, each with a preview.
