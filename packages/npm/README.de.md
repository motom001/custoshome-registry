# Nginx Proxy Manager

Lässt deinen Assistenten deinen Nginx Proxy Manager lesen: wohin `cloud.home.example` zeigt, welchen Host Nginx ablehnt und warum, welches Zertifikat als Nächstes abläuft, welche Hosts für alle offen sind und welche hinter einer Zugriffsliste liegen. Es ändert nichts: Jedes Werkzeug liest nur.

Das Paket spricht mit Nginx Proxy Manager **im Heimnetz**, über die API seiner Admin-Oberfläche (Port 81), mit einem Benutzer nur für CustosHome. Nichts geht über eine Cloud. Reines Nginx ohne Nginx Proxy Manager hat keine solche API und wird nicht abgedeckt.

## Einrichten

1. Öffne in Nginx Proxy Manager **Users → Add User**. Gib einen Namen wie „CustosHome“ und eine ausgedachte eigene E-Mail-Adresse (z. B. `custos@home.example`) ein und lass **Administrator** aus.
2. Wähle unter **Permissions** dieses Benutzers **Item visibility: All items** und **View only** für Proxy Hosts, Redirection Hosts, 404 Hosts, Streams, Access Lists und Certificates.
3. Setz ein Passwort für den Benutzer (**Change Password**). Lass die Zwei-Faktor-Anmeldung für diesen Benutzer aus: CustosHome meldet sich selbst an.
4. Öffne in CustosHome das Paket und trag ein:

| Einstellung                     | Was                                                                                   |
| ------------------------------- | ------------------------------------------------------------------------------------- |
| Adresse von Nginx Proxy Manager | die Admin-Oberfläche, z. B. `http://192.168.1.3:81`                                   |
| E-Mail-Adresse                  | die E-Mail-Adresse des Benutzers aus Schritt 1                                        |
| Passwort                        | das Passwort aus Schritt 3; CustosHome hält es versiegelt, der Assistent sieht es nie |

Bei `https` mit selbst signiertem Zertifikat prüfst du dessen Fingerabdruck im Reiter Einstellungen des Pakets und vertraust ihm.

## Werkzeuge

| Werkzeug                | Was es beantwortet                                                                                                       |
| ----------------------- | ------------------------------------------------------------------------------------------------------------------------ |
| `npm.hosts.list`        | Proxy-Hosts mit Ziel, Weiterleitungen, 404-Hosts; HTTPS, Zertifikat, Zugriffsliste, aus oder abgelehnt                   |
| `npm.hosts.get`         | ein Host: Ziel, Zertifikat und wann es abläuft, HTTPS, HTTP/2, HSTS, Websockets, Locations, Fehler                       |
| `npm.streams.list`      | TCP- und UDP-Streams, eingehender Port und Ziel                                                                          |
| `npm.certificates.list` | Zertifikate, das am frühesten ablaufende zuerst, mit verbleibenden Tagen und wie viele Hosts es nutzen                   |
| `npm.access_lists.list` | Zugriffslisten: wie viele Benutzer, welche Adressen erlaubt oder gesperrt sind, wie viele Hosts sie nutzen               |
| `npm.system.info`       | Version, wie viele Hosts und Streams, welche aus sind oder von Nginx abgelehnt werden, das nächste ablaufende Zertifikat |

Eigene Nginx-Konfiguration eines Hosts wird nie ausgelesen, weil sie Passwörter oder Tokens enthalten kann; das Paket sagt nur, dass es eine gibt. Benutzernamen und Passwörter von Zugriffslisten erscheinen ebenfalls nie. Hosts ein- oder ausschalten und Zertifikate erneuern folgen später, jeweils mit Vorschau und Bestätigung.
