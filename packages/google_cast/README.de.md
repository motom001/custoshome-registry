# Google Cast

Lässt deinen Assistenten deinen Chromecast und deinen Android-TV oder Google-TV lesen: welche App läuft, was spielt (Titel, Serie oder Interpret, Position), wie laut es ist, ob es stumm ist und ob das Gerät im Standby ist. Es ändert nichts: Jedes Werkzeug liest nur.

Das Paket spricht das **lokale Cast-Protokoll** mit dem Gerät im Heimnetz (TLS auf Port 8009), so wie ein Handy herausfindet, was ein Chromecast spielt. Nichts geht über eine Cloud von Google, und das Gerät braucht kein Koppeln und keinen Entwicklermodus.

## Einrichten

1. Finde die IP-Adresse des Geräts heraus, etwa in deinem Router, und gib ihm dort eine feste Adresse.
2. Leg in CustosHome für jedes Gerät eine eigene Verbindung an (das Paket hat mehrere Instanzen), gib ihr den Namen, den der Assistent nutzen soll, etwa „Fernseher Wohnzimmer“, und trag ein:

| Einstellung             | Was                                                          |
| ----------------------- | ------------------------------------------------------------ |
| Adresse des Cast-Geräts | `https://<IP-Adresse>:8009`, z. B. `https://192.0.2.50:8009` |

Die Adresse beginnt mit `https://`, weil Cast TLS spricht; eine Webseite steckt nicht dahinter. Android TV und Google TV antworten nur, wenn Cast eingebaut ist (das ist fast immer so; bei manchen muss es unter Einstellungen, Apps, Google Cast oder Chromecast built-in eingeschaltet werden).

## Werkzeuge

| Werkzeug                   | Was es beantwortet                                                                                                  |
| -------------------------- | ------------------------------------------------------------------------------------------------------------------- |
| `google_cast.devices.list` | das Gerät: App, spielt oder pausiert, Titel, Lautstärke, Standby oder nicht erreichbar                              |
| `google_cast.devices.get`  | das Gerät ganz: App und ihr Statustext, Titel, Serie oder Interpret, Position und Länge, Lautstärke, Stumm, Eingang |
| `google_cast.system.info`  | ob das Gerät antwortet                                                                                              |

Jedes Gerät ist eine Instanz des Pakets, deshalb nimmt jedes Werkzeug `instance`, den Kurznamen des Geräts, sobald es mehr als eines gibt; der Assistent kann einzelne Geräte erlaubt bekommen und andere nicht (`google_cast.@wohnzimmer.devices.get`).

Die Daten folgen den Smart-Home-Werkzeugen von CustosHome ([docs/smart-home-tools.md](https://github.com/motom001/custoshome/blob/main/docs/smart-home-tools.md)): Art `video_player`, `on_off` (nur wenn das Gerät sagt, ob es im Standby ist), `level` (Lautstärke in %), `app` und `playback_state` (nach den Matter-Clustern Application Launcher und Media Playback), der Rest unter `other`.

## Gut zu wissen

- **An oder aus:** Ein Cast-Gerät meldet „Standby“ nur, wenn es das weiß. Ein Fernseher mit eingebautem Cast weiß es meist; ein Chromecast am HDMI nur über HDMI-CEC. Meldet es nichts, sagt das Paket das, statt zu raten. Ein ganz ausgeschalteter Fernseher antwortet gar nicht und erscheint als „nicht erreichbar“.
- **Zertifikat:** Cast-Geräte machen alle paar Tage ein neues selbst signiertes Zertifikat, deshalb lässt es sich nicht festhalten. Die Verbindung ist verschlüsselt, aber CustosHome kann das Gerät nicht von einem anderen unter derselben Adresse in deinem Heimnetz unterscheiden. Deshalb liest das Paket nur, und spricht nur mit den Adressen, die du bestätigt hast.
- Lautstärke, Abspielen und Pause und Apps starten folgen als Stufe 2, jeweils mit Vorschau und Bestätigung.
