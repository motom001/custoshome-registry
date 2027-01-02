# FRITZ!Box

Lässt deinen Assistenten deine AVM FRITZ!Box im Blick behalten: Ist das Internet da, wie schnell ist die Leitung und welche öffentliche Adresse hat sie; welche WLANs sind an und wie viele Geräte nutzen sie; welche Geräte sind gerade im Heimnetz, per LAN oder WLAN, und welche sind Gäste; wie steht das Mesh mit seinen Repeatern; welche Ports sind freigegeben; wer hat angerufen, wer hat etwas aufgesprochen; was zeigen die Smart-Home-Steckdosen und Heizkörperregler; was steht in den Ereignissen; braucht FRITZ!OS ein Update. Wo du es erlaubst, ändert er auch etwas: schaltet das Gäste-WLAN ein, weckt einen Rechner, sperrt einem Gerät das Internet, schaltet eine Steckdose, verbindet das Internet neu oder startet die Box neu. Jede Änderung siehst du zuerst, und sie läuft erst, wenn du sie bestätigst.

Das Paket hat nur vier Werkzeuge, damit du jedes in deinem Assistenten nur einmal erlaubst. Zwei davon erreichen jede Aktion von TR-064, die deine FRITZ!Box anbietet, eins zum Suchen und Lesen, eins zum Ändern.

Das Paket spricht mit der FRITZ!Box **im Heimnetz** über TR-064, die Schnittstelle, die AVM für Anwendungen anbietet. Nichts geht über MyFRITZ! oder eine andere Cloud. Ein FRITZ!Repeater oder FRITZ!Powerline spricht auch TR-064; leg jeden als eigene Verbindung an.

## Einrichten

1. In der FRITZ!Box **Heimnetz → Netzwerk → Netzwerkeinstellungen** öffnen und **Zugriff für Anwendungen zulassen** (TR-064) einschalten.
2. Unter **System → FRITZ!Box-Benutzer** einen eigenen Benutzer für CustosHome anlegen, mit dem Recht **FRITZ!Box Einstellungen**. Für Anrufe und Anrufbeantworter zusätzlich **Sprachnachrichten, Faxnachrichten, FRITZ!App Fon und Anrufliste**, für Steckdosen und Heizkörperregler **Smart Home**. Zugang aus dem Internet ist nicht nötig.
3. In CustosHome eine Verbindung des Pakets anlegen und eintragen:

| Einstellung           | Was                                                                                                  |
| --------------------- | ---------------------------------------------------------------------------------------------------- |
| Adresse der FRITZ!Box | TR-064 mit Port: `https://192.168.178.1:49443` (oder `http://192.168.178.1:49000`), oder `fritz.box` |
| Benutzername          | der Benutzer aus Schritt 2; nur leer, wenn deine Box allein mit ihrem Kennwort anmeldet              |
| Kennwort              | das Kennwort dieses Benutzers; CustosHome hält es versiegelt, der Assistent sieht es nie             |

4. Über HTTPS zeigt die FRITZ!Box ein selbst signiertes Zertifikat: In den Einstellungen der Verbindung das Zertifikat genau dieser Adresse (mit Port 49443) prüfen und ihm dort vertrauen. Ab dann wird nur genau dieses Zertifikat angenommen. Ein anderswo vertrautes Zertifikat gilt nur, wo seine Namen die Adresse abdecken: Das Zertifikat der Box nennt `fritz.box`, nicht immer ihre IP-Adresse.

CustosHome erkennt eine FRITZ!Box auf der Seite „Gefunden“ an ihrer Ankündigung im Netz (SSDP), am Titel ihrer Weboberfläche oder, nur als Hinweis, an der Netzwerkkarte von AVM, und trägt die Adresse ein.

## Werkzeuge

| Werkzeug                   | Art    | Was es beantwortet oder tut                                                                                                                                                                                                                                                                                  |
| -------------------------- | ------ | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| `fritzbox.overview`        | Lesen  | Modell, FRITZ!OS und Update, Internet (seit wann, Art, IPv4 und IPv6, Leitungsgeschwindigkeit), WLANs, Geräte online, DECT-Mobilteile; die öffentlichen Adressen auch als Daten (`internet.ipv4`, `internet.ipv6`)                                                                                           |
| `fritzbox.devices.list`    | Lesen  | Geräte im Heimnetz mit IP, MAC, LAN-Port oder WLAN, Geschwindigkeit, Gast, Internet gesperrt; mit `device` eins im Detail mit seinem WLAN-Signal                                                                                                                                                             |
| `fritzbox.box.read`        | Lesen  | ein Bereich (`area`): system, internet, wlan, lan, mesh, ports, dect, smarthome, phone, calls, answering_machine, log, firmware; oder das ganze TR-064: `find` durchsucht die Aktionen deiner Box, `service` und `soap_action` lesen eine                                                                    |
| `fritzbox.box.change`      | Ändern | eine Aktion (`action`): WLAN ein oder aus, Gerät wecken oder umbenennen, sein Internet sperren oder freigeben, Steckdose schalten, neu verbinden, neu starten; `call` für jede andere Aktion von TR-064                                                                                                      |
| `fritzbox.service.items`   | Lesen  | sagt, ob die Box antwortet, das Internet verbunden ist und die Internetrufnummern angemeldet sind, und warum nicht, mit FRITZ!OS und dem Update, das die Box selbst meldet. Sagt nur, wie viele Nummern nicht angemeldet sind, nicht welche                                                                  |
| `fritzbox.service.sensors` | Lesen  | nennt die Geschwindigkeit der Leitung, den DSL-Störabstand, wie lange Box und Verbindung laufen und wie viele Geräte online sind. Ohne Namen und Rufnummern                                                                                                                                                  |
| `fritzbox.service.wifi`    | Lesen  | sagt für jedes WLAN, ob es an ist und wie viele Geräte es hat, mit seinem Namen. Ein eigenes Werkzeug, damit du die Namen unter Berechtigungen für dich behalten kannst                                                                                                                                      |
| `fritzbox.service.phones`  | Lesen  | sagt für jede Internetrufnummer, ob sie beim Anbieter angemeldet ist, und für jedes DECT-Mobilteil, ob es verbunden ist, mit voller Nummer und Namen. Ob IP-Telefone an der Box angemeldet sind, sagt TR-064 nicht. Ein eigenes Werkzeug, damit du die Nummern unter Berechtigungen für dich behalten kannst |

Werkzeuge zum Ändern fragen bei jedem Aufruf nach deiner Bestätigung und stehen im Protokoll; eine neue Verbindung eines Assistenten beginnt ohne sie. Ein Werksreset wird nie gemacht. WLAN-Schlüssel, Kennwörter von Telefonie, DynDNS und VPN, PINs, die Zugangsdaten des Providers und die Sitzungs-IDs der Box werden nie gezeigt (dort steht `(hidden)`), auch nicht beim allgemeinen Lesen.

Gerätelisten, Anrufliste und Anrufbeantworter zeigen, was allen im Haushalt gehört. Wer sie lesen darf, entscheidet die Berechtigungsmatrix von CustosHome.
