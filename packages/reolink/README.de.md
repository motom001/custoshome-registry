# Reolink-Kameras

Lässt deinen Assistenten deine Reolink-Kameras, deinen NVR oder Home Hub lesen: ob eine Kamera gerade eine Person sieht, welche Aufnahmen es heute gibt und was sie ausgelöst hat, ob die SD-Karte voll ist, welche Kamera offline ist, und die Stream-Adressen für go2rtc. Es ändert nichts und zeigt **keine Bilder und kein Video**: Jedes Werkzeug liest nur, und das Paket schickt nur `Login`, `Logout`, `Search` und eine feste Liste von `Get…`-Befehlen.

Das Paket spricht mit dem Gerät **im Heimnetz**, über seine lokale HTTP-API (`/cgi-bin/api.cgi`). Nichts geht über die Reolink-Cloud. Jeder Aufruf meldet sich an, fragt und meldet sich wieder ab, so belegt er nie dauerhaft eine der wenigen Sitzungen des Geräts.

## Privatsphäre

Kameras sehen Menschen, und nicht nur die, die sie eingerichtet haben. Deshalb:

- liefert das Paket **nur Text**: Zeiten, Längen, Größen, Auslöser und Zustände, nie ein Standbild, einen Frame oder einen Stream;
- zeigt es Stream-Adressen nur mit den Platzhaltern `<user>` und `<password>`; die echten bleiben versiegelt in CustosHome;
- öffnet es keinen Stream und lädt keine Aufnahme herunter;
- läuft es nur für die Personen, die der Besitzer in der Rechte-Matrix erlaubt hat, und jeder Aufruf wird protokolliert.

Standbilder für den Assistenten und eine Live-Ansicht im Browser (WebRTC über go2rtc) können später folgen, nur wenn der Besitzer sie je Kamera einschaltet; siehe [custoshome#27](https://github.com/motom001/custoshome/issues/27).

## Einrichten

1. **Leg einen Benutzer nur für CustosHome an**, in der Reolink-App oder der Weboberfläche unter Einstellungen > Benutzerverwaltung (bei einem NVR am NVR). Gib ihm die Stufe **Gast** (in der App „Benutzer“), nicht Admin: Ein Gast darf das Gerät, die Erkennungen und die Aufnahmen sehen, aber nichts ändern. `reolink.device.info` erinnert dich, wenn der Benutzer ein Admin ist.
2. Achte darauf, dass HTTP oder HTTPS unter Netzwerk > Erweitert > Port-Einstellungen an ist (neuere Firmware hat HTTP ab Werk aus; dann `https://` nehmen).
3. Öffne in CustosHome das Paket und trag ein:

| Einstellung                     | Was                                                                                                                    |
| ------------------------------- | ---------------------------------------------------------------------------------------------------------------------- |
| Adresse der Kamera oder des NVR | die Adresse seiner Weboberfläche, z. B. `http://192.168.1.50` oder `https://192.168.1.50`; der Port, wenn nicht 80/443 |
| Benutzername                    | der Benutzer aus Schritt 1                                                                                             |
| Passwort                        | das Passwort dieses Benutzers; CustosHome hält es versiegelt, der Assistent sieht es nie                               |

Bei `https` zeigt das Gerät ein selbst signiertes Zertifikat: Prüf seinen Fingerabdruck im Reiter Einstellungen des Pakets und vertrau ihm. Das Paket erreicht eine Adresse: Ein NVR oder Home Hub bringt alle seine Kanäle mit; von mehreren Kameras ohne NVR liest es vorerst eine.

## Werkzeuge

| Werkzeug                  | Was es beantwortet                                                                                                     |
| ------------------------- | ---------------------------------------------------------------------------------------------------------------------- |
| `reolink.device.info`     | Modell, Kamera, NVR oder Home Hub, Firmware, Kanäle online, Speicher, Uhrzeit auf dem Gerät, Ports an und aus          |
| `reolink.channels.list`   | Kanäle mit Nummer, Name, Modell, online oder offline (eine einzelne Kamera hat Kanal 0)                                |
| `reolink.detection.state` | Bewegung gerade jetzt, und Person, Fahrzeug, Tier, Gesicht oder Paket, wo die Kamera KI-Erkennung hat                  |
| `reolink.recordings.list` | Aufnahmen eines Tages, die neueste zuerst, mit Zeit, Länge, Größe und Auslöser; Anzahl je Auslöser; Tage mit Aufnahmen |
| `reolink.storage.info`    | SD-Karten und Festplatten mit Größe, freiem Platz und Zustand; Aufnahme an oder aus, Überschreiben, wenn voll          |
| `reolink.streams.list`    | Auflösung, Codec, Bild- und Bitrate von Haupt- und Substream, RTSP- und FLV-Adressen, ein `streams:`-Block für go2rtc  |

Der Auslöser einer Aufnahme (Person, Fahrzeug, Tier, Bewegung, Zeitplan, Türklingel, Paket) wird aus ihrem Dateinamen gelesen. Reolink dokumentiert das nicht; der Aufbau folgt dem, was die Community herausgefunden hat (ReolinkLinux-Wiki, reolink_aio). Benennt eine Firmware ihre Dateien anders, werden die Aufnahmen ohne Auslöser aufgelistet.

## Später: WebRTC mit go2rtc

`reolink.streams.list` gibt schon den Block aus, den go2rtc braucht:

```yaml
streams:
  front_door:
    - rtsp://<user>:<password>@192.168.1.50:554/h265Preview_01_main
  front_door_sub:
    - rtsp://<user>:<password>@192.168.1.50:554/h264Preview_01_sub
```

go2rtc macht daraus WebRTC für den Browser; der H.264-Substream läuft überall, ein H.265-Hauptstream nur in manchen Browsern. Ein Paket `go2rtc` und eine Live-Ansicht in der Workbench hinter der Anmeldung von CustosHome, mit einem Recht je Kamera, sind in [custoshome#27](https://github.com/motom001/custoshome/issues/27) skizziert.
