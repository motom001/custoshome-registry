# UGREEN NAS

Lets your assistant read your UGREEN NAS (UGOS Pro): is the system fine, how warm and busy is it, how full are the storage pools and volumes, does a disk report a problem. It changes nothing: every tool only reads.

The package talks to the NAS **in the home network**, through the same API the web interface of UGOS uses. Nothing goes through the UGREEN cloud. UGREEN does not document this API; paths and fields follow what the web interface uses and what the community has found, so a new UGOS version may change them.

## Setting up

1. In UGOS, create an own user for CustosHome (Control Panel → Users), without two-factor sign-in. Status and storage may need an administrator; try a normal user first.
2. In CustosHome, open the package and set:

| Setting            | What                                                                                                     |
| ------------------ | -------------------------------------------------------------------------------------------------------- |
| Address of the NAS | the local address with port, e.g. `http://192.168.1.40:9999` (https: port 9443)                          |
| User name          | the user from step 1                                                                                     |
| Password           | its password; CustosHome keeps it sealed, it goes to the NAS only encrypted, the assistant never sees it |

3. For https, check and trust the certificate of the NAS in the package settings.

The sign-in works like the web interface: the NAS hands out a public key, the package encrypts the password with it (RSA) and keeps the token the NAS gives back.

## Tools

| Tool                  | What it answers                                                                                |
| --------------------- | ---------------------------------------------------------------------------------------------- |
| `ugreen.system.info`  | model, UGOS version, system state, temperature, fans, CPU load and temperature, memory, uptime |
| `ugreen.storage.list` | storage pools (RAID level, state, fill level), volumes, disks (model, size, state, hours, °C)  |

Disk temperatures come from the task manager of UGOS, not from SMART, so no sleeping disk is woken.

## Deutsch

Lässt deinen Assistenten dein UGREEN-NAS (UGOS Pro) lesen: Läuft das System sauber, wie warm und ausgelastet ist es, wie voll sind Speicherpools und Volumes, meldet eine Festplatte ein Problem. Es ändert nichts: Jedes Werkzeug liest nur.

Das Paket spricht mit dem NAS **im Heimnetz**, über dieselbe API, die die Weboberfläche von UGOS nutzt. Nichts geht über die UGREEN-Cloud. UGREEN dokumentiert diese API nicht; Pfade und Felder folgen der Weboberfläche und dem, was die Community herausgefunden hat, eine neue UGOS-Version kann sie ändern.

**Einrichten:** In UGOS einen eigenen Benutzer für CustosHome anlegen (Systemsteuerung → Benutzer), ohne Zwei-Faktor-Anmeldung; Status und Speicher brauchen eventuell einen Administrator, zuerst mit einem normalen Benutzer probieren. In CustosHome beim Paket **Adresse des NAS** (z. B. `http://192.168.1.40:9999`, https: Port 9443), **Benutzername** und **Passwort** eintragen; CustosHome hält das Passwort versiegelt, es geht nur verschlüsselt an das NAS, der Assistent sieht es nie. Bei https das Zertifikat des NAS in den Einstellungen des Pakets prüfen und ihm vertrauen.

**Werkzeuge:** NAS-Überblick (Modell, UGOS-Version, Systemzustand, Temperatur, Lüfter, CPU-Last und -Temperatur, Speicher, Laufzeit), Speicher und Festplatten (Pools mit RAID-Stufe, Zustand und Füllstand, Volumes, Festplatten mit Modell, Größe, Zustand, Betriebsstunden und Temperatur). Die Temperaturen kommen aus dem Task-Manager von UGOS, nicht aus SMART, damit keine schlafende Festplatte geweckt wird.
