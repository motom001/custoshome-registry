# UGREEN-NAS

Lässt deinen Assistenten dein UGREEN-NAS (UGOS Pro) lesen: Ist das System in Ordnung, wie warm und ausgelastet ist es, wie voll sind die Speicherpools und Volumes, meldet eine Platte ein Problem. Es ändert nichts: Jedes Werkzeug liest nur.

Das Paket spricht mit dem NAS **im Heimnetz**, über dieselbe API, die die Weboberfläche von UGOS nutzt. Nichts geht über die UGREEN-Cloud. UGREEN dokumentiert diese API nicht; Pfade und Felder folgen dem, was die Weboberfläche nutzt und die Community herausgefunden hat, eine neue UGOS-Version kann sie also ändern.

## Einrichten

1. Leg in UGOS einen eigenen Benutzer für CustosHome an (Systemsteuerung → Benutzer), ohne Zwei-Faktor-Anmeldung. Zustand und Speicher brauchen eventuell einen Administrator; probier es zuerst mit einem normalen Benutzer.
2. Öffne in CustosHome das Paket und trag ein:

| Einstellung     | Was                                                                                                         |
| --------------- | ----------------------------------------------------------------------------------------------------------- |
| Adresse des NAS | die lokale Adresse mit Port, z. B. `http://192.168.1.40:9999` (https: Port 9443)                            |
| Benutzername    | der Benutzer aus Schritt 1                                                                                  |
| Passwort        | sein Passwort; CustosHome hält es versiegelt, es geht nur verschlüsselt zum NAS, der Assistent sieht es nie |

3. Bei https prüfst du in den Einstellungen des Pakets das Zertifikat des NAS und vertraust ihm.

Die Anmeldung funktioniert wie in der Weboberfläche: Das NAS gibt einen öffentlichen Schlüssel heraus, das Paket verschlüsselt das Passwort damit (RSA) und behält das Token, das das NAS zurückgibt.

## Werkzeuge

| Werkzeug              | Was es beantwortet                                                                                                        |
| --------------------- | ------------------------------------------------------------------------------------------------------------------------- |
| `ugreen.system.info`  | Modell, UGOS-Version, Systemzustand, Temperatur, Lüfter, CPU-Last und -Temperatur, Speicher, Laufzeit                     |
| `ugreen.storage.list` | Speicherpools (RAID-Stufe, Zustand, Füllstand), Volumes, Platten (Steckplatz, Modell, Größe, Zustand, Stunden, °C, SMART) |

Zustände kommen in Worten (normal, Warnung, beeinträchtigt …), so wie die Weboberfläche von UGOS sie nennt; ein Code, den noch niemand kennt, erscheint als „code N“. Die Plattentemperaturen kommen aus der Plattenliste von UGOS, nicht aus SMART. Die SMART-Werte (bei einer NVMe-SSD Abnutzung, verbleibende Lebensdauer und geschriebene Daten) liest das Paket nur für Platten, die wach sind: UGOS ruft dafür smartctl auf, und das würde eine schlafende Platte wecken.
