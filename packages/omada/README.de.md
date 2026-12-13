# Omada

Lässt deinen Assistenten dein TP-Link-Omada-Netzwerk lesen: Ist die Internetleitung online und wie gut ist sie; welches Gateway, welcher Switch oder Access Point ist nicht verbunden; welche Geräte sind gerade im Netz, über welches WLAN und mit welchem Signal; wovor hat der Controller gewarnt. Es ändert nichts: Jedes Werkzeug liest nur.

Das Paket spricht mit dem Omada-Controller **im Heimnetz** (Software-Controller oder OC200/OC300) über seine Open API. Nichts geht über die Omada-Cloud.

## Einrichten

1. Öffne im Controller **Globale Ansicht → Einstellungen → Plattform-Integration → Open API** und leg eine neue Anwendung an: Modus **Client**, Rolle **Viewer** (nur lesen), Site-Rechte für die Sites, die der Assistent sehen darf.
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

| Werkzeug                 | Was es beantwortet                                                                                     |
| ------------------------ | ------------------------------------------------------------------------------------------------------ |
| `omada.network.overview` | je Site: Internetleitung (online, IP, Anbieter, Latenz, Verlust), verbundene Geräte, Clients, Probleme |
| `omada.devices.list`     | Gateways, Switches, Access Points mit Zustand, IP, Laufzeit, CPU, Speicher, Firmware, Uplink           |
| `omada.clients.list`     | gerade verbundene Clients: IP, WLAN, Access Point und Signal oder Kabel-Port; Zeit und Datenverkehr    |
| `omada.logs.list`        | Warnungen (oder Ereignisse) der letzten Stunden                                                        |

Die Client-Listen zeigen die Geräte aller im Haushalt. Wer sie lesen darf, entscheidet die Rechte-Matrix von CustosHome.
