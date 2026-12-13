# InfluxDB

Lets your assistant read your InfluxDB: which buckets or databases there are, which measurements, fields and tags they hold, and what a value did over an hour, a day or a year, as single values or one value per window (mean, min, max, sum …). It changes nothing: every tool only reads, and the token is meant to have read rights only.

The package talks to InfluxDB **in the home network**. Nothing goes through a cloud. It works with InfluxDB 1 (for example the InfluxDB add-on of Home Assistant), 2 and 3, and finds out by itself which one runs.

## How it stays read-only and small

- **InfluxDB 1 and 3** are asked in InfluxQL through `GET /query`. On GET, InfluxDB itself runs only `SELECT` and `SHOW` and refuses `SELECT … INTO` and anything that changes data.
- **InfluxDB 2** is asked in Flux, but only in Flux the package writes itself from checked names. There is no raw Flux, since Flux can write (`to()`) or reach other hosts (`http.post()`), whatever the token. A raw query on InfluxDB 2 goes in InfluxQL through the 1.x API, read-only like on version 1.
- **Every time series query has a range**: at most _days per query_ days of single values (31 unless set), or with a window (`every`) at most as many windows as _rows per query_.
- **No query returns more than _rows per query_ rows** (500 unless set, at most 5,000). The package puts the limit into the query and cuts the answer as well.
- A raw InfluxQL statement must be one `SELECT` with a time condition in `WHERE`, or one `SHOW`; no `INTO`, no second statement, no comments. Without `LIMIT` the package adds the row limit; a larger `LIMIT` is refused.
- CustosHome ends a request after 30 seconds and an answer at 10 MB.

## Setting up

1. Make a read-only sign-in for CustosHome:

   | Version    | How                                                                                                                                                                                                                                                                                        |
   | ---------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
   | InfluxDB 1 | a user with only READ rights: `CREATE USER custoshome WITH PASSWORD '…'`, then `GRANT READ ON "homeassistant" TO custoshome` for each database. Without sign-in (`auth-enabled = false`) leave user name and password empty.                                                               |
   | InfluxDB 2 | an API token with only read rights: in the web interface **Load Data → API Tokens → Generate API Token → Custom API Token**, tick **Read** for the buckets it may see and nothing under Write; or `influx auth create --org <org> --read-buckets --description CustosHome`.                |
   | InfluxDB 3 | Enterprise: a database token with only read rights, `influxdb3 create token --permission "db:homeassistant:read" --name custoshome`. Core knows only admin tokens; the package still only reads, because `GET /query` cannot change anything, but the token itself could, so keep it safe. |

2. In CustosHome, open the package and set:

| Setting                | What                                                                                                   |
| ---------------------- | ------------------------------------------------------------------------------------------------------ |
| Address of InfluxDB    | with port, e.g. `http://192.168.1.2:8086` (InfluxDB 1 and 2) or `http://192.168.1.2:8181` (InfluxDB 3) |
| Version                | _Find out by itself_ unless the package cannot tell                                                    |
| Token                  | the read-only token of InfluxDB 2 or 3; CustosHome keeps it sealed, the assistant never sees it        |
| User name, Password    | only for InfluxDB 1 with sign-in; the password is kept sealed like the token                           |
| Rows per query at most | 500 unless set, at most 5,000                                                                          |
| Days per query at most | 31 unless set: how far a query of single values may reach; with a window it may reach further          |

With `https` and a self-signed certificate, check and trust its fingerprint in the Settings tab of the package.

On InfluxDB 1, `query-timeout` and `max-select-point` in the `[coordinator]` section of `influxdb.conf` make InfluxDB itself stop queries that grow too large, for every client.

## Tools

| Tool                         | What it answers                                                                                                                    |
| ---------------------------- | ---------------------------------------------------------------------------------------------------------------------------------- |
| `influxdb.server.info`       | version and query language, whether InfluxDB is ready, how many buckets or databases, the limits of the package                    |
| `influxdb.buckets.list`      | buckets (InfluxDB 2) or databases (InfluxDB 1 and 3) and how long they keep data                                                   |
| `influxdb.measurements.list` | the measurements of a bucket or database                                                                                           |
| `influxdb.schema.get`        | fields (with type on InfluxDB 1 and 3) and tag keys of a measurement                                                               |
| `influxdb.tags.values`       | the values of one tag key, e.g. every `entity_id`                                                                                  |
| `influxdb.data.query`        | values of a measurement in a range (`start`, `stop`), filtered by tags (`where`), split by tags (`by`), per window (`every`, `fn`) |
| `influxdb.query.influxql`    | one read-only InfluxQL statement (`SELECT` with a time range, or `SHOW`)                                                           |

Writing or deleting data is not planned; if it ever comes, it comes as its own tool with a preview and a confirmation.

## Deutsch

Lässt deinen Assistenten deine InfluxDB lesen: welche Buckets oder Datenbanken es gibt, welche Measurements, Felder und Tags darin stecken, und wie sich ein Wert über eine Stunde, einen Tag oder ein Jahr entwickelt hat, als einzelne Werte oder ein Wert je Zeitfenster (Mittel, Minimum, Maximum, Summe …). Es ändert nichts: Jedes Werkzeug liest nur, und der Token soll nur Leserechte haben.

Das Paket spricht mit InfluxDB **im Heimnetz**, nichts geht über eine Cloud. Es kann InfluxDB 1 (zum Beispiel das InfluxDB-Add-on von Home Assistant), 2 und 3 und erkennt selbst, welche läuft.

**Nur lesend und klein:** InfluxDB 1 und 3 werden in InfluxQL über `GET /query` gefragt; bei GET führt InfluxDB selbst nur `SELECT` und `SHOW` aus und lehnt `SELECT … INTO` und alles Ändernde ab. InfluxDB 2 wird in Flux gefragt, aber nur mit Flux, das das Paket selbst aus geprüften Namen schreibt; rohes Flux gibt es nicht, weil Flux schreiben (`to()`) oder andere Hosts erreichen kann (`http.post()`). Eine Rohabfrage geht bei InfluxDB 2 in InfluxQL über die 1.x-API. Jede Zeitreihen-Abfrage hat einen Zeitbereich: höchstens _Tage je Abfrage_ (31, wenn nichts gesetzt ist) für einzelne Werte, mit Zeitfenster (`every`) höchstens so viele Fenster wie _Zeilen je Abfrage_. Keine Abfrage liefert mehr als _Zeilen je Abfrage_ Zeilen (500, höchstens 5.000). Eine rohe InfluxQL-Anweisung muss genau ein `SELECT` mit Zeitbedingung in `WHERE` oder ein `SHOW` sein, ohne `INTO`, ohne zweite Anweisung, ohne Kommentare; ohne `LIMIT` setzt das Paket die Zeilengrenze dazu. CustosHome beendet eine Anfrage nach 30 Sekunden und eine Antwort bei 10 MB.

**Einrichten:** Einen Nur-Lese-Zugang für CustosHome anlegen. InfluxDB 1: einen Benutzer nur mit READ-Rechten (`CREATE USER custoshome WITH PASSWORD '…'`, dann `GRANT READ ON "homeassistant" TO custoshome`). InfluxDB 2: einen API-Token nur mit Leserechten (Weboberfläche **Load Data → API Tokens → Generate API Token → Custom API Token**, nur **Read** für die Buckets ankreuzen, nichts unter Write; oder `influx auth create --org <org> --read-buckets --description CustosHome`). InfluxDB 3 Enterprise: einen Datenbank-Token nur mit Leserechten (`influxdb3 create token --permission "db:homeassistant:read" --name custoshome`); InfluxDB 3 Core kennt nur Admin-Tokens, das Paket liest trotzdem nur, weil `GET /query` nichts ändern kann, der Token selbst könnte es aber, also gut verwahren. In CustosHome beim Paket **Adresse von InfluxDB** (mit Port, z. B. `http://192.168.1.2:8086`, bei InfluxDB 3 meist `:8181`), **Version** (meist _Selbst erkennen_), **Token** oder bei InfluxDB 1 **Benutzername** und **Passwort** eintragen, auf Wunsch die Grenzen **Höchstens Zeilen je Abfrage** und **Höchstens Tage je Abfrage**. CustosHome hält Token und Passwort versiegelt, der Assistent sieht sie nie. Bei `https` mit selbst signiertem Zertifikat dessen Fingerabdruck im Reiter Einstellungen prüfen und vertrauen.

**Werkzeuge:** InfluxDB-Überblick, Buckets und Datenbanken auflisten, Measurements auflisten, Felder und Tags eines Measurements lesen, Werte eines Tags auflisten, Zeitreihe abfragen (Zeitbereich, Tag-Filter, Aufteilung nach Tags, Zeitfenster mit Funktion), Nur-Lese-InfluxQL-Abfrage ausführen. Daten schreiben oder löschen ist nicht geplant; käme es je, dann als eigenes Werkzeug mit Vorschau und Bestätigung.
