# Änderungen

## 0.8.0

- `service.sensors` zählt je Access Point die verbundenen Clients und die WLANs, die er sendet, ohne deren Namen. Die Zahlen gehören zum Access Point aus `service.items`; einer, der nicht verbunden ist, hat `null`.

## 0.7.1

- `omada.clients.list` mit `known` sagt, welche Clients jetzt online sind und seit wann. Der Controller nennt bei einem verbundenen Client den Beginn der Verbindung als „zuletzt gesehen“; eine seit einer Woche verbundene Kamera sah dadurch aus, als wäre sie seit einer Woche weg.
- Mit `known` finden `query` und `hours` auch jeden gerade verbundenen Client, auch nach IP-Adresse, Hersteller und Modell; die Suche des Controllers lässt diese aus. Ohne `known` durchsucht `query` auch das Modell und das WLAN.

## 0.7.0

- `service.sensors` nennt die Gateways, Switches und Access Points, die bei den verbundenen Geräten fehlen (`affected`), jeweils mit dem Standort. Die Kennungen sind die aus `service.items`.

## 0.6.1

- `service.items` sagt auch bei einem Netzwerkgerät mit der neuesten Firmware, dass kein Update wartet (`reported` mit `update: false`). Der Controller nennt für ein solches Gerät, oft einen Access Point, keine neueste Version, und das Feld fehlte.

## 0.6.0

- `service.items`, `service.sensors` und `service.wifi` nennen die Adresse, unter der du den Controller im Browser öffnest (`address`), damit ein Programm, das einen Haushalt überwacht, dorthin verlinken kann. Es ist die Adresse der Verbindung; eine, die nur Container erreichen, fehlt.

## 0.5.0

- Neue Werkzeuge `service.items` und `service.sensors`: Zustand, Grund und Firmware des Controllers, jedes Netzwerkgeräts und jeder Internetleitung, die Zahl der Clients und was hilft (`contents/service.yaml`), für Programme, die einen Haushalt überwachen. Nötig ist das CustosHome-Image vom selben Tag oder ein neueres.
- Neues Werkzeug `service.wifi`: die Clients je WLAN mit dessen Namen, getrennt vom Rest, damit du es einzeln erlauben kannst.

## 0.4.3

- Mehr Namen gelten als Geheimnis und bleiben ausgeblendet: jeder Wert, dessen Name auf key endet (etwa WEP- und Verschlüsselungs-Schlüssel), und SNMP-Communitys.

## 0.4.2

- Eine Antwort, die sagt, warum ein Werkzeug seine Aufgabe nicht erledigen konnte (abgelehnte Anmeldung, System nicht erreichbar, unpassende Eingabe), ist als fehlgeschlagen markiert: Der Assistent sieht einen Fehler, und der Verbindungstest zeigt sie rot.

## 0.4.1

- Jede Aktion sagt, welche Rechte sie braucht (Anlegen, Lesen, Ändern, Löschen, Ausführen), damit du sie unter Berechtigungen einzeln erlauben kannst: „Ändern“ zum Umbenennen oder Sperren eines Clients, „Ausführen“ für einen Neustart oder das Schalten eines WLANs. `omada.api.change` mit POST kann alles und braucht alle außer Lesen. Darf ein KI-Assistent hier schon etwas ändern, bestätigst du das einmal in der Zeile des Werkzeugs.

## 0.4.0

- Mehrere Verbindungen: Ein installiertes Paket erreicht mehrere Omada-Controller, jede mit eigenem Namen, eigener Adresse und eigener Anmeldung, und der Assistent hält sie auseinander (`instances: many`, ADR 0004 von basis-app). Die Verbindung, die du hast, behält ihre Einstellungen. Jeder Controller behält sein eigenes Zugriffstoken.

## 0.3.4

- Neues Lesewerkzeug `omada.discovery.findings`: MAC- und IP-Adresse jedes verbundenen Clients, damit die Seite „Gefunden“ von CustosHome am Hersteller der Netzwerkkarte erkennen kann, welches Paket zu einem Gerät passen könnte.

## 0.3.3

- Beschreibungen von Werkzeug-Eingaben mit einem Komma werden dort nicht mehr abgeschnitten; der abgeschnittene Teil hatte dem Eingabeschema unbekannte Schlüssel hinzugefügt.

## 0.3.2

- Jedes Werkzeug hat auch eine deutsche Beschreibung; die deutsche Katalogseite zeigt sie statt der englischen.

## 0.3.1

- Verbirgt auch die Zugangsdaten des Providers (PPPoE, L2TP, PPTP: auch Benutzernamen), RADIUS-Passwörter (`pwd`) und andere Zugangsdaten.
- Seitenweise Listen von `omada.network.read` nennen die Anzahl der Einträge und sagen, wenn der Controller mehr hält als gelesen wurde.

## 0.3.0

- Erreicht die ganze Open API des Controllers mit nur acht Werkzeugen, damit ein Assistent jedes nur einmal erlauben lässt.
- `omada.network.read` liest einen Bereich: Sites, WLANs, Netzwerke und VLANs, Switch-Ports mit PoE, Firmware, die Einstellungen (Internet, Firewall, ACLs, Portweiterleitungen, Routen, DHCP, DNS, VPN, Profile) und Statistiken (Verkehr, Kanäle, Störungen, fremde Access Points, Zustand).
- `omada.devices.list` und `omada.clients.list` zeigen ein Gerät oder einen Client im Detail; `known` listet auch Clients, die gerade offline sind.
- `omada.api.read` durchsucht die Beschreibung der Open API, die der Controller selbst liefert, und liest jeden GET-Endpunkt.
- Ändern mit Bestätigung: `omada.network.change` (Client sperren, umbenennen, neu verbinden; Gerät neu starten, orten, aktualisieren; WLAN ein oder aus; Switch-Port und PoE) und `omada.api.change` für jeden anderen Endpunkt. Dafür braucht die Open-API-Anwendung die Rolle Admin.
- Geheimnisse des Netzwerks (WLAN-Passwörter, VPN-Schlüssel) werden nie gezeigt.

## 0.2.1

- Beschreibung und Änderungen gibt es jetzt auch auf Deutsch (`README.de.md`, `CHANGELOG.de.md`); CustosHome zeigt sie, wenn seine Oberfläche deutsch ist.

## 0.2.0

- CustosHome erkennt dieses Paket an seinem Docker-Image und schlägt es auf der Seite „Gefunden“ mit eingetragener Adresse vor.

## 0.1.0

- Erste Version: Netzwerk-Überblick mit der Internetleitung, Netzwerkgeräte, verbundene Clients, Warnungen und Ereignisse, über die Open API des Controllers im Heimnetz. Nur lesend.
