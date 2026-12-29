# Tests

`influxdb.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of
`@basis-app/packages` against a made-up InfluxDB (a small HTTP server that answers like version 1 with InfluxQL,
version 2 with Flux and CSV, and version 3 with InfluxQL through the 1.x API, with made-up databases, buckets and
readings). It checks each tool's answer and the queries the package writes, that names and values cannot break out
of a query, that ranges and rows stay within the limits of the settings, that raw statements which write, run on or
have no time range are refused before they reach InfluxDB, that only GET reaches InfluxDB apart from the Flux the
package writes itself, that token and password never show in an answer, and that a
change on InfluxDB 1 sends exactly the one statement or the points its preview showed, while a preview sends none.

```sh
WASI_SDK=… bash code/build.sh   # in packages/influxdb
npm test                        # in the registry root
```
