# InfluxDB

Lets your assistant read your InfluxDB: which buckets or databases there are, which measurements, fields and tags they hold, and what a value did over an hour, a day or a year, as single values or one value per window (mean, min, max, sum …). On InfluxDB 1 it can also write, correct and delete readings and set up databases; you always see first what would happen, and nothing changes before you confirm it.

The package talks to InfluxDB **in the home network**. Nothing goes through a cloud. It works with InfluxDB 1 (for example the InfluxDB add-on of Home Assistant), 2 and 3, and finds out by itself which one runs.

## How reading stays read-only and small

- **InfluxDB 1 and 3** are asked in InfluxQL through `GET /query`. On GET, InfluxDB itself runs only `SELECT` and `SHOW` and refuses `SELECT … INTO` and anything that changes data.
- **InfluxDB 2** is asked in Flux, but only in Flux the package writes itself from checked names. There is no raw Flux, since Flux can write (`to()`) or reach other hosts (`http.post()`), whatever the token. A raw query on InfluxDB 2 goes in InfluxQL through the 1.x API, read-only like on version 1.
- **Every time series query has a range**: at most _days per query_ days of single values (31 unless set), or with a window (`every`) at most as many windows as _rows per query_.
- **No query returns more than _rows per query_ rows** (500 unless set, at most 5,000). The package puts the limit into the query and cuts the answer as well.
- A raw InfluxQL statement must be one `SELECT` with a time condition in `WHERE`, or one `SHOW`; no `INTO`, no second statement, no comments. Without `LIMIT` the package adds the row limit; a larger `LIMIT` is refused.
- CustosHome ends a request after 30 seconds and an answer at 10 MB.

## How changes stay safe (InfluxDB 1)

- Three tools change something, and only on InfluxDB 1; InfluxDB 2 and 3 can only be read so far. Creating, changing and deleting are separate rights in CustosHome.
- There is no raw statement that writes. The package builds every statement itself from checked names, and the preview shows it or what it does.
- **Writing:** the preview shows each point (the first 20 in detail) with the old value it would overwrite, and new measurements and fields, so a typing mistake stands out. If one point does not fit (another type, older than the retention policy keeps, the same point twice), none is written.
- **Deleting:** the preview counts the values of each field in every retention policy. InfluxDB deletes whole points; they can be chosen by time and tags, not by a value.
- **What is deleted is gone.** InfluxDB has no undo and no recycle bin. Make a backup (`influxd backup -portable`) before a large clean-up.

## Setting up

1. Make a sign-in for CustosHome, read-only unless it should change something:

   | Version    | How                                                                                                                                                                                                                                                                                        |
   | ---------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
   | InfluxDB 1 | a user with only READ rights: `CREATE USER custoshome WITH PASSWORD '…'`, then `GRANT READ ON "homeassistant" TO custoshome` for each database. Without sign-in (`auth-enabled = false`) leave user name and password empty.                                                               |
   | InfluxDB 2 | an API token with only read rights: in the web interface **Load Data → API Tokens → Generate API Token → Custom API Token**, tick **Read** for the buckets it may see and nothing under Write; or `influx auth create --org <org> --read-buckets --description CustosHome`.                |
   | InfluxDB 3 | Enterprise: a database token with only read rights, `influxdb3 create token --permission "db:homeassistant:read" --name custoshome`. Core knows only admin tokens; the package still only reads, because `GET /query` cannot change anything, but the token itself could, so keep it safe. |

   To let it change something on InfluxDB 1, give the user more: `GRANT ALL ON "homeassistant" TO custoshome` to write and delete readings (WRITE alone is not enough, the preview has to read), or `GRANT ALL PRIVILEGES TO custoshome` to set up databases too, which makes the user an admin.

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

| Tool                         | What it answers                                                                                                                                                                    |
| ---------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `influxdb.server.info`       | version and query language, whether InfluxDB is ready, how many buckets or databases, the limits of the package                                                                    |
| `influxdb.buckets.list`      | buckets (InfluxDB 2) or databases (InfluxDB 1 and 3) and how long they keep data; on InfluxDB 1 also every retention policy and continuous query                                   |
| `influxdb.measurements.list` | the measurements of a bucket or database                                                                                                                                           |
| `influxdb.schema.get`        | fields (with type on InfluxDB 1 and 3) and tag keys of a measurement                                                                                                               |
| `influxdb.tags.values`       | the values of one tag key, e.g. every `entity_id`                                                                                                                                  |
| `influxdb.data.query`        | values of a measurement in a range (`start`, `stop`), filtered by tags (`where`), split by tags (`by`), per window (`every`, `fn`); on InfluxDB 1 from a chosen `retention` policy |
| `influxdb.query.influxql`    | one read-only InfluxQL statement (`SELECT` with a time range, or `SHOW`)                                                                                                           |
| `influxdb.data.write`        | InfluxDB 1, with preview: writes up to 500 points at once, also to correct a value                                                                                                 |
| `influxdb.data.delete`       | InfluxDB 1, with preview: deletes the points of a measurement in a range, filtered by tags                                                                                         |
| `influxdb.setup.change`      | InfluxDB 1, with preview: creates, changes and deletes databases, retention policies and continuous queries; deletes measurements                                                  |
