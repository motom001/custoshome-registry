# MQTT

Verbindet CustosHome mit deinem MQTT-Broker, egal ob Mosquitto, EMQX oder ein anderer. Dein Assistent oder ein Programm liest damit, was Geräte melden, und sendet Nachrichten. Beides geht **nur auf den Topics, die du freigibst**.

Wofür das gut ist:

- **Ein Programm meldet etwas an Home Assistant,** ohne selbst einen Zugang zum Broker zu haben. Es braucht nur einen API-Schlüssel von CustosHome.
- **Dein Assistent schaut nach,** was ein Sensor zuletzt gesendet hat oder ob überhaupt etwas ankommt.

Das Paket [EMQX](../emqx) ist für die Verwaltung eines EMQX-Brokers: Clients, Regeln, Sperren. Es braucht dafür einen Schlüssel seines Dashboards. Zum Lesen und Senden von Nachrichten reicht dieses Paket.

## Einrichten

1. Lege im Broker einen eigenen Benutzer für CustosHome an. Erlaube ihm dort nur die Topics, die er braucht. So gilt die Grenze doppelt: im Broker und in CustosHome.
2. Trage in den Einstellungen des Pakets ein:

| Einstellung                             | Was                                                                                                          |
| --------------------------------------- | ------------------------------------------------------------------------------------------------------------ |
| Adresse des Brokers                     | `http://192.168.1.4:1883` ohne Verschlüsselung, `https://192.168.1.4:8883` mit TLS; der Port gehört dazu     |
| Benutzername, Passwort                  | der Benutzer aus Schritt 1; CustosHome hält das Passwort versiegelt                                          |
| Topics, die gelesen werden dürfen       | eines je Zeile, mit den Platzhaltern `+` und `#`. Leer: Es lässt sich nichts lesen                           |
| Topics, auf die geschrieben werden darf | eines je Zeile, ebenso. Leer: Es lässt sich nichts senden                                                    |
| Client-ID                               | unter diesem Namen steht die Verbindung im Broker; ohne Angabe `custoshome-` und der Kurzname der Verbindung |

`http` und `https` sagen hier nur, ob die Verbindung verschlüsselt ist; gesprochen wird MQTT. Bei TLS mit selbst signiertem Zertifikat prüfst und bestätigst du dessen Fingerabdruck in den Einstellungen.

**Verbindung testen** zeigt, ob die Anmeldung klappt und welche Topics gelten.

### Verschiedene Rechte für verschiedene Programme

Die Topics gelten je Verbindung. Soll ein Programm etwas anderes dürfen als dein Assistent, lege eine zweite Verbindung zum selben Broker an, mit eigenen Topics und am besten mit eigenem Benutzer. Unter **Berechtigungen** erlaubst du jedem API-Schlüssel nur seine Verbindung. Alle Verbindungen arbeiten gleichzeitig.

## Werkzeuge

| Werkzeug                 | Art    | Was es tut                                                                                               |
| ------------------------ | ------ | -------------------------------------------------------------------------------------------------------- |
| `mqtt.connection.status` | Lesen  | verbindet sich und zeigt Version, Verschlüsselung und freigegebene Topics                                |
| `mqtt.messages.read`     | Lesen  | die gespeicherte Nachricht eines `topic`; mit `seconds` (bis 60) hört es mit. Platzhalter erlaubt        |
| `mqtt.topics.list`       | Lesen  | die Topics unter einem `prefix`; mit `seconds` auch solche, auf denen nur ab und zu etwas kommt          |
| `mqtt.messages.publish`  | Ändern | sendet eine oder bis zu 100 Nachrichten (`messages`) und sagt für jede, ob der Broker sie angenommen hat |

Senden fragt zuerst nach, solange du es unter **Berechtigungen** nicht anders einstellst.

## Aus einem Programm senden

1. Unter **Mein Konto** einen API-Schlüssel anlegen, der ändern darf.
2. Unter **Berechtigungen** in der Spalte dieses Schlüssels `mqtt.messages.publish` für seine Verbindung **ohne Nachfrage** erlauben und alles andere abschalten. Dieselbe Zeile auch in der Spalte **Rolle: Person** ohne Nachfrage erlauben: Ein Schlüssel darf nie mehr als seine Person, auch wenn sie Admin ist. Deine KI-Verbindungen fragen weiter nach, wie in ihren eigenen Spalten eingestellt. Fehlt eines von beiden, antwortet CustosHome mit `202` und fragt dich.
3. Senden, hier über die Verbindung mit dem Kurznamen `berichte`:

```sh
curl -X POST http://192.168.1.10:8080/rest/v1/mqtt/@berichte/messages/publish \
  -H "Authorization: Bearer bas_key_…" \
  -H "Content-Type: application/json" \
  -d '{"messages": [
        {"topic": "berichte/zustand", "payload": "ok", "retain": true},
        {"topic": "berichte/anzahl", "payload": "3", "retain": true}
      ]}'
```

Die Antwort:

```json
{
  "text": "…",
  "data": {
    "results": [
      { "topic": "berichte/zustand", "ok": true, "status": "confirmed" },
      { "topic": "berichte/anzahl", "ok": true, "status": "confirmed" }
    ]
  }
}
```

Je Nachricht:

| Feld      | Pflicht | Was                                                                                         |
| --------- | ------- | ------------------------------------------------------------------------------------------- |
| `topic`   | ja      | ein genaues Topic, ohne Platzhalter                                                         |
| `payload` | ja      | der Inhalt als Text, auch JSON als Text; bis 200.000 Zeichen                                |
| `retain`  | nein    | `true`: Der Broker speichert die Nachricht. Mit leerem `payload` löscht er die gespeicherte |
| `qos`     | nein    | 1, wenn nichts angegeben ist. Bei 0 bestätigt der Broker nichts                             |

| `status`    | `ok`    | Was es heißt                                                                 |
| ----------- | ------- | ---------------------------------------------------------------------------- |
| `confirmed` | `true`  | Der Broker hat die Nachricht bestätigt                                       |
| `sent`      | `true`  | abgeschickt mit QoS 0, ohne Bestätigung                                      |
| `refused`   | `false` | abgelehnt, von dieser Verbindung oder vom Broker; der Grund steht in `error` |
| `unknown`   | `false` | Die Verbindung brach ab; niemand weiß, ob die Nachricht ankam                |
| `not_sent`  | `false` | nicht gesendet                                                               |

**Ist nicht alles angekommen, steht `"failed": true` in der Antwort,** auch dann mit HTTP 200. Ist auch nur ein Topic nicht freigegeben, wird keine der Nachrichten gesendet.

## Gut zu wissen

- **Eine Nachricht an ein Gerät kann sofort etwas schalten:** eine Lampe, ein Schloss, eine Heizung. Gib zum Schreiben nur frei, was wirklich nötig ist, und nicht `#`.
- **Bricht die Verbindung ab,** verbindet sich das Paket einmal neu und sendet Unbestätigtes mit QoS 1 noch einmal. Eine Nachricht kann so doppelt ankommen. Danach beginnt jeder Aufruf mit einer frischen Verbindung.
- **Ohne TLS gehen Passwort und Nachrichten unverschlüsselt durchs Heimnetz.**
- **Ältere Broker** sprechen nur MQTT 3.1.1. Sie bestätigen auch Nachrichten, die sie wegen ihrer eigenen Regeln verwerfen. `connection.status` sagt, ob das bei dir so ist.
- **Ein Broker kennt nur Topics mit gespeicherter Nachricht.** Alles andere findet `topics.list` nur, wenn gerade etwas gesendet wird.
- **Topics, die mit `$` beginnen,** wie `$SYS`, deckt ein Platzhalter am Anfang nicht ab. Trage sie ausdrücklich ein.
- **Passwörter und Schlüssel** in gelesenen Nachrichten (`password`, `token`, `network_key` …) werden am Namen ihres Felds erkannt und verdeckt. Ein Geheimnis unter anderem Namen ist zu sehen.
- **Grenzen:** 100 Nachrichten und 1 MB je Aufruf beim Senden, 200 Nachrichten beim Lesen.
