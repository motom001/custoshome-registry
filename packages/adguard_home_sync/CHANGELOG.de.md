# Änderungen

## 0.2.0

- Neue Werkzeuge `service.items` und `service.sensors`: AdGuard Home Sync und jedes AdGuard Home dahinter sagen, wie es ihnen geht, und alles, was die Metriken hergeben, kommt als Messwert für Programme, die einen Haushalt überwachen: die Abgleiche sowie Anfragen, geblockte Anfragen, Antwortzeit, Upstreams und Anfragetypen, je Server und für alle zusammen.
- `adguard_home_sync.stats.get` zählt auch alle AdGuard Home zusammen und nennt Upstreams und Anfragetypen.
- Neues Werkzeug `adguard_home_sync.top.list`: die häufigsten und die am häufigsten geblockten Domains, die Clients und die Upstreams aller AdGuard Home in einer Rangliste.

## 0.1.0

- Erste Version: Zustand von Quelle und Replikaten mit dem Ergebnis des letzten Abgleichs, Log und Zahlen von AdGuard Home Sync; einen Abgleich starten und das Log leeren, jeweils mit Vorschau.
