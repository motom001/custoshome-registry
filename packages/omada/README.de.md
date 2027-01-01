# Omada

Lässt deinen Assistenten dein TP-Link-Omada-Netzwerk betreuen: Ist die Internetleitung online und wie gut ist sie; welches Gateway, welcher Switch oder Access Point ist nicht verbunden; welche Geräte sind gerade im Netz, über welches WLAN und mit welchem Signal; wie WLANs, VLANs, Switch-Ports, Firewall und VPN eingerichtet sind; welche Firmware fällig ist; wovor hat der Controller gewarnt. Wo du es erlaubst, ändert er auch etwas: sperrt einen Client, startet ein Gerät neu, schaltet ein WLAN oder einen Switch-Port ein oder aus. Jede Änderung wird zuerst gezeigt und läuft erst, wenn du sie bestätigst.

Das Paket hat nur acht Werkzeuge, du erlaubst also jedes einmal in deinem Assistenten. Zwei davon erreichen die ganze Open API deines Controllers (rund 2.500 Endpunkte ab Version 6), eines zum Suchen und Lesen, eines zum Ändern.

Das Paket spricht mit dem Omada-Controller **im Heimnetz** (Software-Controller oder OC200/OC300) über seine Open API. Nichts geht über die Omada-Cloud.

## Einrichten

1. Öffne im Controller **Globale Ansicht → Einstellungen → Plattform-Integration → Open API** und leg eine neue Anwendung an: Modus **Client**, Rolle **Viewer** (nur lesen) oder **Admin** (dann gehen auch die zwei Änderungswerkzeuge), Site-Rechte für die Sites, die der Assistent sehen darf.
2. Kopiere das **Client-Secret**; der Controller zeigt es nur einmal. Unter **Ansehen** findest du die Client-ID und die Interface-Adresse.
3. Öffne in CustosHome das Paket und trag ein:

| Einstellung             | Was                                                                               |
| ----------------------- | --------------------------------------------------------------------------------- |
| Adresse des Controllers | die Interface-Adresse, z. B. `https://192.168.1.10:8043` (OC200: `https://<IP>`)  |
| Client-ID               | aus Schritt 2                                                                     |
| Client-Secret           | aus Schritt 2; CustosHome hält es versiegelt, der Assistent sieht es nie          |
| Omada-ID                | nur wenn das Paket sagt, dass der Controller sie nicht nennt; auf derselben Seite |

4. Der Controller zeigt ein selbst signiertes Zertifikat: Prüf in den Einstellungen des Pakets das Zertifikat der Adresse und vertrau ihm. Ab dann wird nur genau dieses Zertifikat angenommen.

## Werkzeuge

| Werkzeug                   | Art    | Was es beantwortet oder tut                                                                                                                                                                                                                      |
| -------------------------- | ------ | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| `omada.network.overview`   | lesen  | je Site: Internetleitung (online, IP, Anbieter, Latenz, Verlust), verbundene Geräte, Clients, Probleme                                                                                                                                           |
| `omada.devices.list`       | lesen  | Gateways, Switches, Access Points mit Zustand, IP, Laufzeit, CPU, Speicher, Firmware, Uplink; mit `device` eines im Detail (Funk, Kanäle, WAN-Ports, neuere Firmware)                                                                            |
| `omada.clients.list`       | lesen  | gerade verbundene Clients; mit `known` auch die offline; mit `client` einer im Detail (VLAN, Kanal, SNR, Ratenbegrenzung, feste IP)                                                                                                              |
| `omada.discovery.findings` | lesen  | MAC- und IP-Adresse jedes verbundenen Clients, für die Seite „Gefunden“ von CustosHome                                                                                                                                                           |
| `omada.logs.list`          | lesen  | Warnungen (oder Ereignisse) der letzten Stunden                                                                                                                                                                                                  |
| `omada.network.read`       | lesen  | ein Bereich (`area`): Sites, WLANs, Netzwerke und VLANs, Switch-Ports, Firmware; Einstellungen (Internet, Firewall, ACLs, Portweiterleitungen, Routen, DHCP, DNS, VPN, Profile …); Statistiken (Verkehr, Kanäle, Störungen …)                    |
| `omada.api.read`           | lesen  | die ganze Open API: `find` durchsucht die Beschreibung, die der Controller selbst liefert, `path` liest jeden GET-Endpunkt                                                                                                                       |
| `omada.network.change`     | ändern | eine Aktion (`action`): Client sperren oder entsperren, umbenennen, neu verbinden; Gerät neu starten, orten, aktualisieren; WLAN ein- oder ausschalten; Switch-Port ändern oder sein PoE neu starten                                             |
| `omada.api.change`         | ändern | jedes POST, PUT, PATCH oder DELETE der Open API; die Vorschau zeigt, was der Endpunkt jetzt hält                                                                                                                                                 |
| `omada.service.items`      | lesen  | sagt für den Controller, jedes Gateway, jeden Switch und Access Point und jede Internetleitung, ob sie arbeiten und warum nicht, mit der laufenden Firmware und der neueren, die der Controller meldet                                           |
| `omada.service.sensors`    | lesen  | zählt die Clients (Kabel, WLAN, Gäste) und die verbundenen Geräte, nennt die fehlenden sowie Latenz und Paketverlust jeder Internetleitung, und zählt je Access Point die verbundenen Clients und die WLANs, die er sendet. Ohne Namen der WLANs |
| `omada.service.wifi`       | lesen  | zählt die Clients jedes WLANs, mit dem Namen des WLANs. Ein eigenes Werkzeug, damit du die Namen unter Berechtigungen für dich behalten kannst                                                                                                   |

Die WLANs, die ein Access Point sendet, sind die, die im Controller für ihn eingeschaltet sind. Ob eines seiner Funkmodule aus ist oder ein Zeitplan ein WLAN pausiert, steckt nicht in dieser Zahl. Ein Access Point, der nicht verbunden ist, hat keine Zahlen, und nach den WLANs wird bei den ersten 60 verbundenen Access Points gefragt.

Änderungswerkzeuge fragen bei jedem Aufruf nach deiner Bestätigung und werden protokolliert; eine neue Verbindung eines Assistenten beginnt ohne sie. WLAN-Passwörter, VPN-Schlüssel, RADIUS-Secrets, die Zugangsdaten des Providers (PPPoE) und andere Geheimnisse des Netzwerks werden nie gezeigt (dort steht `(hidden)`), auch nicht über `omada.api.read`.

Die Client-Listen zeigen die Geräte aller im Haushalt. Wer sie lesen darf, entscheidet die Rechte-Matrix von CustosHome.
