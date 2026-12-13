# TVHeadend

Lässt deinen Assistenten deinen TVHeadend-Server lesen: welche Sender es gibt, was gerade läuft, wann ein Film kommt, welche Aufnahmen geplant, fertig oder fehlgeschlagen sind, wie gut das Signal jedes Tuners ist und wer gerade schaut. Es ändert nichts: Jedes Werkzeug liest nur.

Das Paket spricht mit TVHeadend **im Heimnetz**, über seine eigene HTTP-API (die der Weboberfläche, Port 9981). Nichts geht über eine Cloud. Tuner eines SAT>IP-Servers (zum Beispiel eines Xoro SAT>IP Server 8100), die TVHeadend nutzt, erscheinen unter `tvheadend.tuners.list` mit Signal, SNR und Fehlern.

## Einrichten

1. Öffne in TVHeadend **Konfiguration → Benutzer → Passwörter** und leg einen Benutzer an, z. B. `custoshome`, mit einem langen Passwort.
2. Leg unter **Konfiguration → Benutzer → Zugriffseinträge** einen Eintrag für diesen Benutzer an, mit **Weboberfläche** und **Videorekorder** (um die Aufnahmen zu sehen). Wähle unter **Change parameters** mindestens **Rights** aus: Ohne das übergeht TVHeadend die angehakten Rechte und antwortet mit 403. Hake **Admin** nur an, wenn der Assistent Tuner und Zuschauer sehen soll: TVHeadend zeigt diese nur Admins. Das Paket schickt nur GET-Anfragen, egal mit welchen Rechten.
3. Stell unter **Konfiguration → Allgemein → Basis → HTTP-Server-Einstellungen** die **Authentifizierungsart** auf **Plain und Digest**. Das Paket kann auf eine Digest-Abfrage nicht antworten, deshalb meldet es sich im Klartext an; im Heimnetz ist das der übliche Kompromiss, und mit einer `https`-Adresse vor TVHeadend ist das Passwort unterwegs verschlüsselt.
4. Öffne in CustosHome das Paket und trag ein:

| Einstellung           | Was                                                                                                             |
| --------------------- | --------------------------------------------------------------------------------------------------------------- |
| Adresse von TVHeadend | die lokale Adresse mit Port, z. B. `http://192.168.1.40:9981`; in Docker besser eine IP als `.local`            |
| Benutzername          | der Benutzer aus Schritt 1; leer, wenn ein Zugriffseintrag die Adresse von CustosHome ohne Passwort hereinlässt |
| Passwort              | das Passwort aus Schritt 1; CustosHome hält es versiegelt, der Assistent sieht es nie                           |

## Werkzeuge

Zeiten gehen in UTC hinaus; der Assistent rechnet sie in deine Ortszeit um.

| Werkzeug                    | Was es beantwortet                                                                                                      |
| --------------------------- | ----------------------------------------------------------------------------------------------------------------------- |
| `tvheadend.channels.list`   | Sender mit Nummer, an oder aus; Filter nach Namensteil (`query`)                                                        |
| `tvheadend.epg.now`         | was jetzt auf jedem Sender läuft oder auf einem (`channel`)                                                             |
| `tvheadend.epg.search`      | kommende Sendungen nach `title` und/oder `channel`, bis zu `limit` (20)                                                 |
| `tvheadend.recordings.list` | Aufnahmen `upcoming` (geplant), `finished` (fertig) oder `failed` (fehlgeschlagen) mit Sender, Start, Zustand und Größe |
| `tvheadend.tuners.list`     | jeder Tuner mit dem, was er empfängt, Signal, SNR, Bitrate und Fehlern (Admin-Benutzer)                                 |
| `tvheadend.clients.list`    | laufende Streams und Aufnahmen mit Client, Benutzer, Sender, Zustand und Fehlern (Admin-Benutzer)                       |
| `tvheadend.system.info`     | Name und Version, wie viele Aufnahmen geplant und fehlgeschlagen sind, Tuner in Gebrauch                                |

Aufnahmen planen und abbrechen folgen als Stufe 2, jeweils mit Vorschau und Bestätigung.
