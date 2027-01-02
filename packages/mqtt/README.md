# MQTT

Connects CustosHome to your MQTT broker, whether Mosquitto, EMQX or another one. Your assistant or a program reads what devices report and sends messages, both **only on the topics you allow**.

What it is good for:

- **A program reports something to Home Assistant** without access to the broker of its own. All it needs is an API key of CustosHome.
- **Your assistant looks up** what a sensor sent last, or whether anything arrives at all.

The package [EMQX](../emqx) is for running an EMQX broker: clients, rules, bans. For that it needs a key of its dashboard. To read and send messages, this package is enough.

## Set up

1. Make a user of its own for CustosHome in the broker. Allow it only the topics it needs there. So the limit holds twice: in the broker and in CustosHome.
2. Enter in the settings of the package:

| Setting                    | What                                                                                                      |
| -------------------------- | --------------------------------------------------------------------------------------------------------- |
| Address of the broker      | `http://192.168.1.4:1883` without encryption, `https://192.168.1.4:8883` with TLS; the port belongs to it |
| User name, password        | the user of step 1; CustosHome keeps the password sealed                                                  |
| Topics that may be read    | one per line, with the wildcards `+` and `#`. Empty: nothing can be read                                  |
| Topics that may be written | one per line, the same way. Empty: nothing can be sent                                                    |
| Client id                  | the name of the connection in the broker; `custoshome-` and the short name of the connection unless given |

Here `http` and `https` only say whether the connection is encrypted; what is spoken is MQTT. With TLS and a self-signed certificate you check and confirm its fingerprint in the settings.

**Test connection** shows whether the sign-in works and which topics hold.

### Different rights for different programs

The topics hold for each connection. If a program may do something else than your assistant, add a second connection to the same broker, with its own topics and best with its own user. Under **Rights** you allow each API key only its connection. All connections work at the same time.

## Tools

| Tool                     | Kind  | What it does                                                                                      |
| ------------------------ | ----- | ------------------------------------------------------------------------------------------------- |
| `mqtt.connection.status` | read  | connects and shows version, encryption and allowed topics                                         |
| `mqtt.messages.read`     | read  | the retained message of a `topic`; with `seconds` (up to 60) it listens. Wildcards allowed        |
| `mqtt.topics.list`       | read  | the topics below a `prefix`; with `seconds` also those on which something comes only now and then |
| `mqtt.messages.publish`  | write | sends one or up to 100 messages (`messages`) and says for each whether the broker took it         |

Sending asks first, unless you set it differently under **Rights**.

## Send from a program

1. Under **My account** make an API key that may change things.
2. Under **Rights**, in the column of this key, allow `mqtt.messages.publish` for its connection **without asking** and switch everything else off. Allow the same row without asking in the column **Role: person**, too: a key never may do more than its person, also when that is an admin. Your AI connections keep asking, as set in their own columns. If one of the two is missing, CustosHome answers with `202` and asks you.
3. Send, here over the connection with the short name `reports`:

```sh
curl -X POST http://192.168.1.10:8080/rest/v1/mqtt/@reports/messages/publish \
  -H "Authorization: Bearer bas_key_…" \
  -H "Content-Type: application/json" \
  -d '{"messages": [
        {"topic": "reports/state", "payload": "ok", "retain": true},
        {"topic": "reports/count", "payload": "3", "retain": true}
      ]}'
```

The answer:

```json
{
  "text": "…",
  "data": {
    "results": [
      { "topic": "reports/state", "ok": true, "status": "confirmed" },
      { "topic": "reports/count", "ok": true, "status": "confirmed" }
    ]
  }
}
```

For each message:

| Field     | Needed | What                                                                                      |
| --------- | ------ | ----------------------------------------------------------------------------------------- |
| `topic`   | yes    | one exact topic, without wildcards                                                        |
| `payload` | yes    | the content as text, JSON as text too; up to 200,000 characters                           |
| `retain`  | no     | `true`: the broker keeps the message. With an empty `payload` it deletes the one it keeps |
| `qos`     | no     | 1 unless given. With 0 the broker confirms nothing                                        |

| `status`    | `ok`    | What it means                                                  |
| ----------- | ------- | -------------------------------------------------------------- |
| `confirmed` | `true`  | the broker confirmed the message                               |
| `sent`      | `true`  | sent with QoS 0, without confirmation                          |
| `refused`   | `false` | refused, by this connection or by the broker; `error` says why |
| `unknown`   | `false` | the connection broke; nobody knows whether the message arrived |
| `not_sent`  | `false` | not sent                                                       |

**If not everything arrived, the answer holds `"failed": true`,** with HTTP 200 as well. If only one topic is not allowed, none of the messages is sent.

## Good to know

- **A message to a device can switch something at once:** a lamp, a lock, a heating. Allow for writing only what is really needed, and not `#`.
- **When the connection breaks,** the package connects once more and sends what is unconfirmed with QoS 1 again. So a message may arrive twice. After that, every call begins with a fresh connection.
- **Without TLS the password and the messages cross the home network unencrypted.**
- **Older brokers** speak MQTT 3.1.1 only. They also confirm messages that they drop because of their own rules. `connection.status` says whether yours is one of them.
- **A broker only knows topics with a retained message.** `topics.list` finds everything else only while something is being sent.
- **Topics that begin with `$`,** such as `$SYS`, are not covered by a wildcard at the start. Enter them explicitly.
- **Passwords and keys** in messages that are read (`password`, `token`, `network_key` …) are recognised by the name of their field and hidden. A secret under another name can be seen.
- **Limits:** 100 messages and 1 MB for each call when sending, 200 messages when reading.
