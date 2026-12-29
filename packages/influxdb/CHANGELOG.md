# Changelog

## 0.3.0

- InfluxDB 1 can be changed, each time with a preview: `data.write` writes and corrects readings and shows the old value, `data.delete` deletes readings of a period and counts them first, `setup.change` sets up databases, retention policies and continuous queries and deletes measurements. Your sign-in needs more rights for this (see the readme); with a read-only user everything stays as it was.
- `data.query` reads from a chosen retention policy (`retention`), and `buckets.list` shows every retention policy and continuous query of InfluxDB 1.
- CustosHome recognises the container `influxdb` on its page "Found".
- Checked against InfluxDB 1.13.2. A user who lacks a right is told so, instead of hearing that the password is wrong.
- A range or `LIMIT` beyond the settings is marked as failed too.

## 0.2.1

- An answer that says why a tool could not do its job (a refused sign-in, a system that cannot be reached, an input that does not fit) is marked as failed: the assistant sees an error, and the connection test shows it red.

## 0.2.0

- Several connections: one installed package reaches several InfluxDB servers, each with its own name, address and sign-in, and the assistant tells them apart (`instances: many`, ADR 0004 of basis-app). The connection you have keeps its settings.

## 0.1.2

- Every tool has a German description too; the German catalogue page shows it instead of the English one.

## 0.1.1

- The description and the changes come in German too (`README.de.md`, `CHANGELOG.de.md`); CustosHome shows them when its interface is German.

## 0.1.0

- First version: overview, buckets and databases, measurements, fields and tags, tag values, time series with range, windows and row limit, and one read-only InfluxQL statement, for InfluxDB 1, 2 and 3. Read only.
