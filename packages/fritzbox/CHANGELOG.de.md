# Änderungen

## 0.4.0

- `overview` nennt die öffentlichen Adressen auch als Daten (`internet`: `connected`, `ipv4`, `ipv6`), damit ein Skript sie lesen kann, ohne den Text zu durchsuchen, zum Beispiel um einen DNS-Eintrag aktuell zu halten. Ohne Verbindung sind sie `null`.

## 0.3.0

- `service.items`, `service.sensors`, `service.wifi` und `service.phones` nennen die Adresse, unter der du die FRITZ!Box im Browser öffnest (`address`), damit ein Programm, das einen Haushalt überwacht, dorthin verlinken kann: `http://` und die IP-Adresse oder `fritz.box` der Verbindung. Bei einem anderen Namen fehlt sie.

## 0.2.0

- Neue Werkzeuge `service.items` und `service.sensors`: Zustand und Grund von Box, Internet und Telefonie, FRITZ!OS, Geschwindigkeit und Güte der Leitung und was hilft (`contents/service.yaml`), für Programme, die einen Haushalt überwachen. Nötig ist das CustosHome-Image vom selben Tag oder ein neueres.
- Neue Werkzeuge `service.wifi` (Geräte je WLAN mit dessen Namen) und `service.phones` (welche Rufnummern angemeldet, welche Mobilteile verbunden sind), getrennt vom Rest, damit du sie einzeln erlauben kannst.

## 0.1.5

- Eine Antwort, die sagt, warum ein Werkzeug seine Aufgabe nicht erledigen konnte (abgelehnte Anmeldung, System nicht erreichbar, unpassende Eingabe), ist als fehlgeschlagen markiert: Der Assistent sieht einen Fehler, und der Verbindungstest zeigt sie rot.

## 0.1.4

- Jede Aktion sagt, welche Rechte sie braucht (Anlegen, Lesen, Ändern, Löschen, Ausführen), damit du sie unter Berechtigungen einzeln erlauben kannst: „Ausführen“ zum Schalten des WLANs oder einer Steckdose, „Ändern“ zum Umbenennen oder Sperren eines Geräts. Die Aktion `call` kann alles und braucht alle außer Lesen. Darf ein KI-Assistent hier schon etwas ändern, bestätigst du das einmal in der Zeile des Werkzeugs.

## 0.1.3

- Jedes Werkzeug hat auch eine deutsche Beschreibung; die deutsche Katalogseite zeigt sie statt der englischen.

## 0.1.2

- Die Funde tragen deutsche Namen (AVM-Netzwerkkarte, FRITZ!Box-Weboberfläche) für die deutsche Katalogseite.

## 0.1.1

- Ist die Box nicht erreichbar, sagt die Antwort warum: ein selbst signiertes Zertifikat, dem CustosHome noch nicht vertraut (mit dem Weg, ihm unter „Zertifikat prüfen“ zu vertrauen, oder `http://<box>:49000`), ein geschlossener Port, ein Name, der sich nicht auflösen lässt, oder gar keine Antwort (anderes VLAN, zweiter Router, Firewall). Den Grund, den CustosHome nennt, gibt sie in Klammern dazu.
- `fritzbox.box.read` mit `ports` sagt, dass Freigaben pro Gerät, vor allem ein Exposed Host, über TR-064 nicht sichtbar sind; null Portfreigaben heißt also nicht, dass die Box nichts weiterleitet.
- Einrichten: Ein anderswo vertrautes Zertifikat gilt nur, wo seine Namen die Adresse abdecken; das Zertifikat der Box nennt `fritz.box`, nicht immer ihre IP-Adresse.

## 0.1.0

- Erste Version: liest eine FRITZ!Box im Heimnetz über TR-064, angemeldet mit eigenem Benutzer (HTTP-Digest-Anmeldung), mit nur vier Werkzeugen.
- `fritzbox.overview`: Modell, FRITZ!OS und Update, Internetleitung, WLANs, Geräte online, DECT-Mobilteile.
- `fritzbox.devices.list`: die Geräte im Heimnetz; eins im Detail mit seinem WLAN-Signal.
- `fritzbox.box.read`: ein Bereich (System, Internet, WLAN, LAN, Mesh, Portfreigaben, DECT, Smart Home, Telefonie, Anrufe, Anrufbeantworter, Ereignisse, Updates) oder jede lesende Aktion von TR-064, gefunden mit `find` in der Beschreibung, die deine Box selbst liefert.
- Ändern mit Bestätigung: `fritzbox.box.change` (WLAN ein oder aus, Gerät wecken oder umbenennen, sein Internet sperren oder freigeben, Steckdose schalten, neu verbinden, neu starten) und `call` für jede andere Aktion; nie ein Werksreset.
- Geheimnisse (WLAN-Schlüssel, Kennwörter, PINs, Zugangsdaten des Providers, Sitzungs-IDs) werden nie gezeigt.
- CustosHome erkennt eine FRITZ!Box an SSDP, am Titel ihrer Weboberfläche und, als Hinweis, an Netzwerkkarten von AVM und schlägt sie auf der Seite „Gefunden“ vor.
