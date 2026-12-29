# AdGuard Home Sync

[AdGuard Home Sync](https://github.com/bakito/adguardhome-sync) kopiert die Einstellungen eines AdGuard Home (der Quelle) auf andere (die Replikate). Mit diesem Paket sieht dein Assistent, ob das noch klappt: Sind alle erreichbar, ist der Schutz überall an, wann lief der letzte Abgleich und was ging schief. Wenn du es bestätigst, startet er sofort einen Abgleich, zum Beispiel nachdem du auf der Quelle eine Regel geändert hast.

Das Paket spricht mit AdGuard Home Sync **im Heimnetz**, über die HTTP-API seiner Weboberfläche. Nichts geht über eine Cloud. Um AdGuard Home selbst zu lesen oder zu prüfen, nimm das Paket `adguard_home`.

## Einrichten

1. Setz in AdGuard Home Sync `API_USERNAME` und `API_PASSWORD` (oder `api.username` und `api.password` in seiner Datei) und starte es neu. Ohne sie lassen ältere Versionen jeden im Heimnetz einen Abgleich starten, und neuere bieten gar keine API an.
2. Wenn du auch die Zahlen willst, setz `API_METRICS_ENABLED=true`.
3. Öffne in CustosHome das Paket und trag ein:

| Einstellung                   | Was                                                                                    |
| ----------------------------- | -------------------------------------------------------------------------------------- |
| Adresse von AdGuard Home Sync | die Adresse seiner Weboberfläche mit Port, z. B. `http://192.168.1.4:8080`             |
| Benutzername                  | der Wert von `API_USERNAME`; nur leer lassen, wenn keiner gesetzt ist                  |
| Passwort                      | der Wert von `API_PASSWORD`; CustosHome hält es versiegelt, der Assistent sieht es nie |

Bei `https` mit selbst signiertem Zertifikat prüfst und bestätigst du dessen Fingerabdruck im Tab „Einstellungen“ des Pakets.

## Werkzeuge

| Werkzeug                       | Was es tut                                                                                                        |
| ------------------------------ | ----------------------------------------------------------------------------------------------------------------- |
| `adguard_home_sync.status.get` | Quelle und Replikate, erreichbar, Schutz an oder aus, läuft ein Abgleich, letzter Abgleich je Replikat, Versionen |
| `adguard_home_sync.stats.get`  | Anfragen, gesperrte Anfragen und Antwortzeit je AdGuard Home, Ergebnis und Dauer des letzten Abgleichs            |
| `adguard_home_sync.logs.list`  | was die Abgleiche geändert haben, Warnungen und Fehler; Filter nach `level` und `search`                          |
| `adguard_home_sync.sync.run`   | kopiert die Einstellungen der Quelle jetzt auf alle Replikate und sagt, wie es lief (Recht: Ausführen)            |
| `adguard_home_sync.logs.clear` | leert das Log der Weboberfläche (Recht: Löschen)                                                                  |

Die letzten beiden ändern etwas: Jedes zeigt zuerst eine Vorschau und wartet auf deine Bestätigung. Ein Abgleich überschreibt auf den Replikaten, was abweicht, und entfernt, was die Quelle nicht hat, soweit AdGuard Home Sync es kopieren soll.

## Gut zu wissen

- AdGuard Home Sync behält die letzten 50 Einträge seines Logs. Bei vielen Replikaten oder nach einem Neustart steht der letzte Abgleich vielleicht nicht mehr darin.
- Ein Abgleich, der länger als 30 Sekunden dauert, läuft von selbst weiter; die Antwort sagt das dann, und `status.get` zeigt das Ergebnis.
- Was kopiert wird, der Zeitplan und die Liste der Replikate stehen in der Datei oder den Umgebungsvariablen von AdGuard Home Sync. Seine API kann sie weder zeigen noch ändern, das Paket also auch nicht.
- Debug-Einträge des Logs können Einstellungen enthalten, deshalb lässt das Paket sie weg.
