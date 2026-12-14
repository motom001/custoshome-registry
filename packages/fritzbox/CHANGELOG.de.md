# Änderungen

## 0.1.1

- Sagt, warum die FRITZ!Box nicht erreichbar ist, mit dem Grund, den CustosHome nennt. Über HTTPS erschien ein nicht vertrautes Zertifikat als „nicht erreichbar“; jetzt nennt die Antwort das Zertifikat und wie man ihm für genau diese Adresse (mit Port 49443) vertraut, oder HTTP auf Port 49000.
- Über HTTPS mit einem vertrauten, selbst signierten Zertifikat getestet, wie es die Box auf Port 49443 zeigt.

## 0.1.0

- Erste Version: liest eine FRITZ!Box im Heimnetz über TR-064, angemeldet mit eigenem Benutzer (HTTP-Digest-Anmeldung), mit nur vier Werkzeugen.
- `fritzbox.overview`: Modell, FRITZ!OS und Update, Internetleitung, WLANs, Geräte online, DECT-Mobilteile.
- `fritzbox.devices.list`: die Geräte im Heimnetz; eins im Detail mit seinem WLAN-Signal.
- `fritzbox.box.read`: ein Bereich (System, Internet, WLAN, LAN, Mesh, Portfreigaben, DECT, Smart Home, Telefonie, Anrufe, Anrufbeantworter, Ereignisse, Updates) oder jede lesende Aktion von TR-064, gefunden mit `find` in der Beschreibung, die deine Box selbst liefert.
- Ändern mit Bestätigung: `fritzbox.box.change` (WLAN ein oder aus, Gerät wecken oder umbenennen, sein Internet sperren oder freigeben, Steckdose schalten, neu verbinden, neu starten) und `call` für jede andere Aktion; nie ein Werksreset.
- Geheimnisse (WLAN-Schlüssel, Kennwörter, PINs, Zugangsdaten des Providers, Sitzungs-IDs) werden nie gezeigt.
- CustosHome erkennt eine FRITZ!Box an SSDP, am Titel ihrer Weboberfläche und, als Hinweis, an Netzwerkkarten von AVM und schlägt sie auf der Seite „Gefunden“ vor.
