# Xoro SAT>IP-Server

Lässt deinen Assistenten deinen Xoro SAT>IP Server 8100 lesen: welche seiner acht Tuner belegt sind, für welchen Client, auf welchem Transponder, mit welchem Signalpegel und welcher Qualität, und wie es dem Server selbst geht. Es ändert nichts: Jedes Werkzeug liest nur.

Der Xoro hat keine dokumentierte API. Das Paket fragt denselben Status ab, den die **Weboberfläche** des Xoro alle paar Sekunden lädt (`POST /cgi-bin/index.cgi` mit `cmd=basic_info`), im Heimnetz. Will der Xoro zuerst eine Anmeldung, meldet sich das Paket so an wie die Weboberfläche (`POST /cgi-bin/login.cgi`) und fragt noch einmal; CustosHome behält das Sitzungs-Cookie des Xoro nur für diesen einen Aufruf, das Paket sieht es nie. Es schickt keinen anderen Befehl, kann also keine Einstellung ändern, kein Update starten und den Server nicht neu starten.

## Einrichten

Öffne in CustosHome das Paket und trag ein:

| Einstellung      | Was                                                                                       |
| ---------------- | ----------------------------------------------------------------------------------------- |
| Adresse des Xoro | die lokale Adresse seiner Weboberfläche, z. B. `http://192.168.1.60`                      |
| Benutzername     | der Benutzer der Weboberfläche, meist `admin`; leer, wenn der Status ohne Anmeldung kommt |
| Passwort         | sein Passwort; CustosHome hält es versiegelt, der Assistent sieht es nie                  |

Die Adresse darf auch `https` sein, zum Beispiel ein Name auf einem Reverse Proxy; CustosHome zeigt dann das Zertifikat einmal zum Bestätigen. Verlangt der Proxy eine eigene Anmeldung, schickt das Paket den Benutzer des Proxys (**Benutzername des Proxys**, **Passwort des Proxys**) mit jeder Anfrage, und die Anmeldung am Xoro obendrauf, wo der Xoro sie will. Die lokale Adresse ist einfacher und hält den Xoro vom Proxy fern.

## Hinweis zur Sicherheit

Der Xoro schützt seine Weboberfläche mit einer Anmeldung, aber nicht vollständig: `/cgi-bin/gmi.cgi` antwortet **ohne Anmeldung** (gesehen mit Firmware 2.2.21, Weboberfläche 4.0.12). Darüber liest und ändert die Weboberfläche Einstellungen, darunter den Servernamen und ein **Zurücksetzen auf Werkseinstellungen mit Neustart**. Wer den Xoro erreichen kann, kann diese Befehle schicken.

- Halte den Xoro in einem eigenen Netz (VLAN) oder hinter einer Firewall-Regel, die nur die SAT>IP-Clients, TVHeadend und CustosHome zu ihm lässt.
- Steht er hinter einem Reverse Proxy, lass den Proxy nur `/cgi-bin/index.cgi`, `/cgi-bin/login.cgi` und was die Weboberfläche braucht durch, nie `/cgi-bin/gmi.cgi` von außen.
- Dieses Paket ruft `gmi.cgi` nie auf; seine Tests prüfen das.

Was ohne Anmeldung antwortet, getestet an einem Xoro mit Weboberfläche 4.0.12 (Build 2017): `/cgi-bin/gmi.cgi` (Einstellungen, Werksreset) und die Versionsdateien `/gmi_sw_ver.txt`, `/gmi_hw_ver.txt`, `/gmi_build_ts.txt`. Alles andere unter `/cgi-bin/index.cgi` (Status, Tuner, Senderliste, Seiten) zeigt die Anmeldeseite, bis man sich angemeldet hat.

Die Weboberfläche kennt nur einen Benutzer, den Admin. Nimm ein langes Passwort und halte den Xoro aus dem Internet heraus.

## Werkzeuge

| Werkzeug                 | Was es beantwortet                                                                                                                      |
| ------------------------ | --------------------------------------------------------------------------------------------------------------------------------------- |
| `xoro_satip.tuners.list` | belegte Tuner mit Client, Transponder (Frequenz, Polarisation, Symbolrate), Standard, Pegel, Qualität, PIDs; `all` auch für freie Tuner |
| `xoro_satip.system.info` | Name, Firmware, Hardware, belegte Tuner, Clients, Speicher, Laufzeit                                                                    |

Pegel (dBm) und Qualität (%) werden so berechnet, wie die Weboberfläche sie zeigt. Nutzt TVHeadend den Xoro, zeigt das Paket TVHeadend dieselben Tuner von seiner Seite, mit eigenen Signal- und Fehlerzählern.
