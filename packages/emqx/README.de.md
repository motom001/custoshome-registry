# EMQX

Damit schaut dein Assistent in deinen MQTT-Broker EMQX: welche Geräte verbunden sind, wer auf ein Topic hört, was ein Sensor zuletzt gemeldet hat, warum ein Gerät in Home Assistant nicht auftaucht. Er kann eine Zeit lang bei einem Topic mithören und, nachdem du bestätigt hast, eine Nachricht senden oder alte aufräumen.

Das Paket spricht mit EMQX **im Heimnetz**, über die API seines Dashboards (Port 18083). Nichts geht über eine Cloud. Es arbeitet mit EMQX Enterprise 6 (`emqx/emqx-enterprise`) und dem quelloffenen EMQX 5.8 (`emqx/emqx`). Andere Broker wie Mosquitto haben keine solche API und sind nicht abgedeckt.

## Einrichten

1. Öffne das Dashboard von EMQX, z. B. `http://192.168.1.4:18083`, und dort **System → API Key → Create**.
2. Gib dem Schlüssel einen Namen wie „CustosHome“ und wähle die Rolle:
   - **Viewer**, wenn der Assistent nur lesen soll. EMQX selbst lehnt dann jede Änderung ab.
   - **Administrator**, wenn er auch bei Topics mithören, Nachrichten senden, löschen, sperren oder Regeln schalten soll.
   - Das quelloffene EMQX kennt keine Rollen; dort darf jeder Schlüssel alles.
3. EMQX zeigt den **Secret Key** nur einmal. Trage beides in den Einstellungen des Pakets ein:

| Einstellung        | Was                                                                         |
| ------------------ | --------------------------------------------------------------------------- |
| Adresse von EMQX   | das Dashboard, z. B. `http://192.168.1.4:18083`, ohne Pfad                  |
| API-Schlüssel      | der API Key aus Schritt 2                                                   |
| Geheimer Schlüssel | der Secret Key; CustosHome hält ihn versiegelt, der Assistent sieht ihn nie |

Bei `https` mit selbst signiertem Zertifikat prüfst und bestätigst du dessen Fingerabdruck im Tab „Einstellungen“ des Pakets.

## Werkzeuge, die lesen

| Werkzeug                    | Was es beantwortet                                                                                          |
| --------------------------- | ----------------------------------------------------------------------------------------------------------- |
| `emqx.system.info`          | Version, Laufzeit, wie viele Clients und Nachrichten, Ports, Lizenz, Alarme                                 |
| `emqx.clients.list`         | Clients mit Benutzer, Adresse, seit wann sie verbunden oder offline sind, verworfene Nachrichten            |
| `emqx.clients.get`          | ein Client: Verbindung, Keep-Alive, Nachrichten, worauf er hört                                             |
| `emqx.subscriptions.list`   | wer worauf hört; mit einem Topic, wer eine Nachricht darauf bekäme                                          |
| `emqx.retained.list`        | gespeicherte Nachrichten (der letzte Stand, den Geräte im Broker hinterlassen haben), auf Wunsch mit Inhalt |
| `emqx.retained.get`         | eine gespeicherte Nachricht ganz                                                                            |
| `emqx.home_assistant.check` | was Geräte bei Home Assistant anmelden: kaputte Einträge, Geräte offline, Befehle, auf die niemand hört     |
| `emqx.topics.heard`         | was eine Aufzeichnung gehört hat: wie viele Nachrichten je Topic, die neuesten mit Inhalt                   |
| `emqx.access.list`          | wie sich Clients anmelden, Benutzer, die Regeln für Topics, wer gesperrt ist                                |
| `emqx.rules.list`           | Regeln mit ihrem SQL, Konnektoren, Aktionen und ob sie verbunden sind                                       |

## Werkzeuge, die etwas ändern

Jedes zeigt zuerst, was passieren würde, und wartet auf dein Ja. Anlegen, Ändern, Löschen und Ausführen sind getrennte Rechte.

| Werkzeug                  | Was es tut                                                                                                                                      |
| ------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------- |
| `emqx.topics.listen`      | lässt EMQX aufzeichnen, was auf einem Topic gesendet wird, 1 Minute bis 24 Stunden lang, oder löscht eine Aufzeichnung                          |
| `emqx.messages.publish`   | sendet eine Nachricht, einmal oder gespeichert; die Vorschau nennt, wer sie bekäme und was sie ersetzt                                          |
| `emqx.retained.delete`    | löscht gespeicherte Nachrichten, still oder mit Bescheid an alle, die zuhören, sodass Home Assistant ein Gerät entfernt, das es nicht mehr gibt |
| `emqx.clients.disconnect` | trennt einen Client; die meisten Geräte verbinden sich von selbst neu                                                                           |
| `emqx.access.change`      | sperrt einen Client, einen Benutzer oder eine Adresse oder hebt die Sperre auf                                                                  |
| `emqx.rules.change`       | schaltet eine Regel an oder aus, verbindet einen Konnektor neu                                                                                  |

## Gut zu wissen

- **Eine Nachricht kann sofort etwas schalten:** eine Lampe, ein Schloss, eine Heizung. Was CustosHome sendet, geht an den Topic-Regeln vorbei, die für deine Geräte gelten.
- **Mithören** nutzt das Log Trace von EMQX. Die Nachrichten liegen in einer Datei von EMQX, bis die Aufzeichnung gelöscht wird, lesbar für alle, die sein Dashboard benutzen dürfen. EMQX kürzt lange Inhalte (nach etwa 1.000 Zeichen, in EMQX 5.8 nach 100) und lässt welche aus, wenn mehrere Hundert Nachrichten in einer Sekunde kommen.
- **Passwörter und Schlüssel** in Nachrichten (`password`, `token`, `network_key` …) werden am Namen ihres Felds erkannt und verdeckt. Ein Geheimnis unter anderem Namen ist zu sehen.
- **Mit Absicht nicht möglich:** MQTT-Benutzer anlegen oder ihre Passwörter ändern, weil das Passwort durch den Assistenten ginge; Regeln und Konnektoren anlegen, bearbeiten oder löschen; alle gespeicherten Nachrichten auf einmal löschen.
