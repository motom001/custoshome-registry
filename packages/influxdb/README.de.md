# InfluxDB

Lässt deinen Assistenten deine InfluxDB lesen: welche Buckets oder Datenbanken es gibt, welche Measurements, Felder und Tags sie enthalten, und wie sich ein Wert über eine Stunde, einen Tag oder ein Jahr entwickelt hat, als einzelne Werte oder ein Wert je Fenster (Mittel, Minimum, Maximum, Summe …). Es ändert nichts: Jedes Werkzeug liest nur, und das Token soll nur Leserechte haben.

Das Paket spricht mit InfluxDB **im Heimnetz**. Nichts geht über eine Cloud. Es funktioniert mit InfluxDB 1 (zum Beispiel dem InfluxDB-Add-on von Home Assistant), 2 und 3 und erkennt selbst, welche läuft.

## Wie es nur liest und klein bleibt

- **InfluxDB 1 und 3** werden in InfluxQL über `GET /query` gefragt. Bei GET führt InfluxDB selbst nur `SELECT` und `SHOW` aus und lehnt `SELECT … INTO` und alles ab, was Daten ändert.
- **InfluxDB 2** wird in Flux gefragt, aber nur in Flux, das das Paket selbst aus geprüften Namen schreibt. Rohes Flux gibt es nicht, denn Flux kann schreiben (`to()`) oder andere Hosts erreichen (`http.post()`), egal welches Token. Eine rohe Abfrage an InfluxDB 2 geht in InfluxQL über die 1.x-API, nur lesend wie bei Version 1.
- **Jede Zeitreihen-Abfrage hat einen Zeitraum:** höchstens _Tage je Abfrage_ Tage einzelner Werte (31, wenn nichts eingestellt ist), oder mit Fenster (`every`) höchstens so viele Fenster wie _Zeilen je Abfrage_.
- **Keine Abfrage liefert mehr als _Zeilen je Abfrage_ Zeilen** (500, wenn nichts eingestellt ist, höchstens 5.000). Das Paket schreibt die Grenze in die Abfrage und kürzt auch die Antwort.
- Eine rohe InfluxQL-Anweisung muss ein `SELECT` mit Zeitbedingung im `WHERE` oder ein `SHOW` sein; kein `INTO`, keine zweite Anweisung, keine Kommentare. Ohne `LIMIT` setzt das Paket die Zeilengrenze; ein größeres `LIMIT` wird abgelehnt.
- CustosHome beendet eine Anfrage nach 30 Sekunden und eine Antwort bei 10 MB.

## Einrichten

1. Leg für CustosHome einen Zugang an, der nur lesen darf:

   | Version    | Wie                                                                                                                                                                                                                                                                                              |
   | ---------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
   | InfluxDB 1 | ein Benutzer nur mit READ-Rechten: `CREATE USER custoshome WITH PASSWORD '…'`, dann `GRANT READ ON "homeassistant" TO custoshome` für jede Datenbank. Ohne Anmeldung (`auth-enabled = false`) Benutzername und Passwort leer lassen.                                                             |
   | InfluxDB 2 | ein API-Token nur mit Leserechten: in der Weboberfläche **Load Data → API Tokens → Generate API Token → Custom API Token**, **Read** für die Buckets ankreuzen, die es sehen darf, und nichts unter Write; oder `influx auth create --org <org> --read-buckets --description CustosHome`.        |
   | InfluxDB 3 | Enterprise: ein Datenbank-Token nur mit Leserechten, `influxdb3 create token --permission "db:homeassistant:read" --name custoshome`. Core kennt nur Admin-Tokens; das Paket liest trotzdem nur, weil `GET /query` nichts ändern kann, aber das Token selbst könnte es, also bewahre es gut auf. |

2. Öffne in CustosHome das Paket und trag ein:

| Einstellung                 | Was                                                                                                                |
| --------------------------- | ------------------------------------------------------------------------------------------------------------------ |
| Adresse von InfluxDB        | mit Port, z. B. `http://192.168.1.2:8086` (InfluxDB 1 und 2) oder `http://192.168.1.2:8181` (InfluxDB 3)           |
| Version                     | _Selbst erkennen_, außer das Paket kann es nicht                                                                   |
| Token                       | das Lese-Token von InfluxDB 2 oder 3; CustosHome hält es versiegelt, der Assistent sieht es nie                    |
| Benutzername, Passwort      | nur für InfluxDB 1 mit Anmeldung; das Passwort wird wie das Token versiegelt                                       |
| Höchstens Zeilen je Abfrage | 500, wenn nichts eingestellt ist, höchstens 5.000                                                                  |
| Höchstens Tage je Abfrage   | 31, wenn nichts eingestellt ist: wie weit eine Abfrage einzelner Werte reichen darf; mit Fenster reicht sie weiter |

Bei `https` mit selbst signiertem Zertifikat prüfst du dessen Fingerabdruck im Reiter Einstellungen des Pakets und vertraust ihm.

Bei InfluxDB 1 lassen `query-timeout` und `max-select-point` im Abschnitt `[coordinator]` der `influxdb.conf` InfluxDB selbst zu groß werdende Abfragen abbrechen, für jeden Client.

## Werkzeuge

| Werkzeug                     | Was es beantwortet                                                                                                                                   |
| ---------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------- |
| `influxdb.server.info`       | Version und Abfragesprache, ob InfluxDB bereit ist, wie viele Buckets oder Datenbanken, die Grenzen des Pakets                                       |
| `influxdb.buckets.list`      | Buckets (InfluxDB 2) oder Datenbanken (InfluxDB 1 und 3) und wie lange sie Daten behalten                                                            |
| `influxdb.measurements.list` | die Measurements eines Buckets oder einer Datenbank                                                                                                  |
| `influxdb.schema.get`        | Felder (mit Typ bei InfluxDB 1 und 3) und Tag-Schlüssel eines Measurements                                                                           |
| `influxdb.tags.values`       | die Werte eines Tag-Schlüssels, z. B. jede `entity_id`                                                                                               |
| `influxdb.data.query`        | Werte eines Measurements in einem Zeitraum (`start`, `stop`), gefiltert nach Tags (`where`), aufgeteilt nach Tags (`by`), je Fenster (`every`, `fn`) |
| `influxdb.query.influxql`    | eine nur lesende InfluxQL-Anweisung (`SELECT` mit Zeitraum, oder `SHOW`)                                                                             |

Daten schreiben oder löschen ist nicht geplant; kommt es je, dann als eigenes Werkzeug mit Vorschau und Bestätigung.
