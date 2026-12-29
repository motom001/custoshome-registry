# go2rtc

Damit kümmert sich dein Assistent um die Kamera-Streams von [go2rtc](https://go2rtc.org): welche Kameras es gibt, wer gerade zusieht, warum ein Bild schwarz bleibt. Er legt Streams an und ändert sie, hält sie verbunden, sagt etwas auf dem Lautsprecher einer Kamera und startet go2rtc neu. Jede Änderung zeigt zuerst eine Vorschau und wartet auf deine Bestätigung.

Das Paket spricht nur mit **deinem eigenen go2rtc**, über dessen HTTP-API, nie über eine Cloud.

## Einrichten

Öffne in CustosHome das Paket und trage ein:

| Einstellung              | Was                                                                                                          |
| ------------------------ | ------------------------------------------------------------------------------------------------------------ |
| Adresse von go2rtc       | die Adresse seiner Oberfläche, z. B. `http://192.168.1.3:1984`; mit `base_path`, falls du einen gesetzt hast |
| Benutzername, Passwort   | nur wenn go2rtc eine Anmeldung verlangt (`username` und `password` unter `api` in der `go2rtc.yaml`)         |
| Benutzername der Kameras | nur zum Anlegen von Kameras, siehe unten                                                                     |
| Passwort der Kameras     | nur zum Anlegen von Kameras; CustosHome hält es versiegelt, der Assistent sieht es nie                       |

go2rtc kennt keine Benutzer mit weniger Rechten: Wer seine API erreicht, darf alles. Richte dort eine Anmeldung ein, und erlaube in der Rechtematrix von CustosHome die Werkzeuge, die etwas ändern, nur, wenn du sie möchtest. Anlegen, Ändern, Entfernen und Schalten sind eigene Rechte.

## Werkzeuge

| Werkzeug                | Was es tut                                                                                                              |
| ----------------------- | ----------------------------------------------------------------------------------------------------------------------- |
| `go2rtc.system.info`    | Version, Zahl der Streams, wie viele laufen, wie viele zusehen                                                          |
| `go2rtc.streams.list`   | Streams mit Quelle, Zustand und Zuschauern                                                                              |
| `go2rtc.streams.get`    | ein Stream: Quellen, Codecs, Datenmenge, Zuschauer, Adressen zum Ansehen; auf Wunsch mit Probe, ob die Kamera antwortet |
| `go2rtc.cameras.find`   | Kameras im Netz von go2rtc (ONVIF, HomeKit, DVRIP) oder die Streams einer Kamera über ONVIF                             |
| `go2rtc.log.list`       | das Protokoll, die neuesten Zeilen zuerst                                                                               |
| `go2rtc.streams.change` | legt einen Stream an, ersetzt seine Quellen, entfernt ihn                                                               |
| `go2rtc.streams.keep`   | hält einen Stream verbunden, damit das Bild sofort da ist, oder beendet das                                             |
| `go2rtc.streams.play`   | sagt einen Text oder spielt eine Tondatei auf dem Lautsprecher einer Kamera oder stoppt das                             |
| `go2rtc.app.restart`    | startet go2rtc neu                                                                                                      |

## Passwörter der Kameras

- **Was da ist, bleibt verdeckt.** Zugangsdaten, Passwörter, Schlüssel, Header und Befehle in Quellen und im Protokoll erscheinen als `***` oder gar nicht. Die Konfigurationsdatei liest das Paket nie.
- **Neue Kameras:** Der Assistent schreibt `rtsp://{user}:{password}@192.168.1.20/stream1`, und das Paket setzt die Zugangsdaten aus seinen Einstellungen ein. Das tut es nur bei Kameras im Heimnetz (private IPv4-Adressen, `fd…`, Namen wie `kamera.local`). Eine Quelle mit ausgeschriebenem Passwort lehnt es ab.
- **Kameras mit verschiedenen Passwörtern:** Lege je Zugang eine Verbindung zum selben go2rtc an.
- **Ändern ersetzt alle Quellen eines Streams.** Ein verdecktes Passwort lässt sich nicht übernehmen, die Zugangsdaten der Kamera müssen also in den Einstellungen stehen.
- go2rtc selbst speichert die Quellen samt Passwörtern in seiner `go2rtc.yaml`.

## Gut zu wissen

- **Mit Absicht nicht möglich:** Quellen, die einen Befehl auf dem Server ausführen (`exec`, `echo`, `expr`), Dateien und Geräte des Servers, FFmpeg-Optionen über die üblichen hinaus, die Konfiguration bearbeiten, Streams ins Internet senden (Publish, WebTorrent) und HomeKit-Kameras koppeln.
- **Bilder** kommen nicht über das Paket; der Assistent bekommt die Adresse, unter der du zusehen kannst.
- **„Idle“ ist normal:** go2rtc verbindet sich mit einer Kamera nur, solange jemand zusieht.
- **Kameras finden** klappt nur in dem Netz, in dem go2rtc steht; in Docker braucht es dafür `network_mode: host`.
- **Die Stimme,** die go2rtc mitbringt (flite), spricht Englisch. Für andere Sprachen spiel eine Tondatei ab.
- Geprüft mit go2rtc 1.11.0.
