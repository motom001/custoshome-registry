# Zertifikatsprüfung

Lässt deinen Assistenten die TLS-Zertifikate der Dienste in deinem Heimnetz (NAS, Router, Reverse Proxy, Mailserver …) lesen und sagen, ob sie vertrauenswürdig sind, zum Namen passen und wie lange sie noch gelten, damit kein Zertifikat unbemerkt abläuft. Es ändert nichts: Jedes Werkzeug liest nur.

Das Paket öffnet selbst keine Verbindung. Es fragt **CustosHome**, das das Zertifikat über HTTPS, reines TLS oder STARTTLS (SMTP, Submission, IMAP, POP3, FTP, LDAP) liest und sonst nichts sendet. CustosHome erreicht nur Hosts in privaten Adressbereichen (den Netzen, in denen es ist, oder den Bereichen, die du einstellst) und die Hosts, die du in den Einstellungen nennst, höchstens 30 Prüfungen in der Minute, und protokolliert jede Prüfung. Das Paket braucht das Recht `network.tls`, das du beim Installieren bestätigst. Es braucht CustosHome mit den Netzwerkprüfungen (ab Dezember 2026).

## Einrichten

| Einstellung              | Was                                                                                                                                                                                                                                                                                  |
| ------------------------ | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| Hosts                    | die Dienste, die zusammen geprüft werden, einer je Zeile, z. B. `nas.home.example:5001` oder `smtp://mail.home.example:587`; hinter einem Reverse Proxy `app.home.example@192.168.1.2` (zur Adresse verbinden, den Namen als SNI senden); `*.home.example` nennt alle Hosts darunter |
| Erlaubte Bereiche        | private Bereiche, deren Dienste geprüft werden dürfen; leer: die Netze von CustosHome                                                                                                                                                                                                |
| Warnen Tage vor dem Ende | ein Zertifikat, das in so vielen Tagen endet, braucht Aufmerksamkeit (21)                                                                                                                                                                                                            |

## Werkzeuge

| Werkzeug                       | Was es beantwortet                                                                                                                                                  |
| ------------------------------ | ------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `tls_check.certificate.check`  | ein Dienst: vertrauenswürdig oder warum nicht (selbst signiert, eigene CA, Kette unvollständig), Name passt, Tage übrig, Namen, TLS-Version, Verschlüsselung, Kette |
| `tls_check.certificates.check` | bis zu zehn Dienste auf einmal, die Hosts der Einstellungen, wenn keine genannt sind, geordnet nach Problem, Aufmerksamkeit und in Ordnung                          |
