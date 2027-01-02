# Änderungen

## 0.3.0

- Die Einträge zum Auswählen stehen in einer Tabelle mit Name, Art, Domain und Ziel, zum Sortieren und Filtern. Ein Schalter gibt alle Einträge frei, auch künftige (von Hand: `*`); er ist aus, bis du ihn einschaltest. Ein älteres CustosHome zeigt die einfache Liste wie bisher.

## 0.2.0

- Das Paket heißt `netcup` (vorher `netcup_dns`), und DNS ist eine Gruppe seiner Werkzeuge: `dns.list` und `dns.set` statt `records.list` und `records.set`. Das Update tritt an seine Stelle; trag die Schlüssel und die freigegebenen Einträge noch einmal ein, erlaube die Werkzeuge unter Berechtigungen neu und ändere die Adresse in deinem Skript.

## 0.1.0

- Erste Version: listet Domains und DNS-Einträge eines netcup-Kundenkontos und gibt einem einzelnen vorhandenen A-, AAAA- oder CNAME-Eintrag einen neuen Wert, nur wo die Einstellungen es erlauben. Nutzt die REST-API für Domains auf CloudDNS und die Legacy-API für die anderen, bei jedem Aufruf neu gewählt.
