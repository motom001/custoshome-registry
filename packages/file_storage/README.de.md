# Dateiablage

Lässt deinen Assistenten mit Dateien auf deinem NAS und deinen Servern arbeiten: „Leg das Dokument auf dem NAS unter Rechnungen ab“, „Was liegt im Ordner Verträge?“, „Hol mir die Stromrechnung vom letzten Jahr“. Geht über **SFTP, WebDAV, FTPS und FTP**, mit einer Verbindung je Server.

## Einrichten

1. Leg auf dem Server am besten einen eigenen Benutzer an, der nur an den Ordner für den Assistenten darf.
2. Installiere dieses Paket in CustosHome und füg eine Verbindung hinzu. Wähle das Protokoll und trag Server, Startordner, Benutzer und Passwort ein (oder bei SFTP einen privaten Schlüssel).
3. **Verbindung testen** zeigt, ob CustosHome hineinkommt und wie viele Einträge der Startordner hat.

| Protokoll | Server, zum Beispiel            | Gut zu wissen                                                                          |
| --------- | ------------------------------- | -------------------------------------------------------------------------------------- |
| SFTP      | `192.168.1.20`                  | Empfohlen. CustosHome merkt sich den Schlüssel des Servers und lehnt einen anderen ab. |
| WebDAV    | `https://192.168.1.20:5006/dav` | Nextcloud: `https://cloud.home.example/remote.php/dav/files/<Benutzer>`                |
| FTPS      | `192.168.1.20`                  | FTP mit TLS; „implizit“ nur für alte Server auf Port 990.                              |
| FTP       | `192.168.1.20`                  | **Unverschlüsselt:** Passwort und Dateien lassen sich unterwegs mitlesen.              |

Hat der Server sein Zertifikat selbst ausgestellt, nennt der Test dessen Fingerabdruck. Vergleiche ihn mit dem Server und trag ihn in den Einstellungen ein; ab dann zählt nur noch dieses Zertifikat.

## Werkzeuge

Sie heißen `file_storage.files.<werkzeug>`, mit Rechten je Verbindung.

- **`list`, `read`, `download`** (lesend): für eine neue Verbindung offen. `read` gibt Textdateien bis 1 MB zurück. `download` gibt dem Assistenten eine Adresse von CustosHome, die 10 Minuten und nur für diese eine Datei gilt; wer die Adresse hat, kommt an die Datei.
- **`store`** (anlegen; zum Ersetzen auch ändern): fragt dich jedes Mal und zeigt Name, Größe und Ort. Eine vorhandene Datei wird nur ersetzt, wenn die Anfrage das sagt.
- **`change`** (Ordner anlegen, verschieben, löschen, jeweils ein eigenes Recht): fragt dich vorher. Ein Ordner wird nur gelöscht, wenn er leer ist. Einen Papierkorb gibt es nicht.

`store` und `change` sieht eine neue Verbindung nicht; erlaube sie unter **Rechte**. Dort kannst du auch das Lesen auf Rückfrage stellen.

## Grenzen

- Dateien bis 200 MB. Dein Reverse-Proxy muss `/upload/` und `/download/` durchlassen und Dateien dieser Größe erlauben.
- Die Umgebung des Chats muss die Adresse von CustosHome erreichen dürfen. Darf sie das nicht, ziehst du eine Datei zum Ablegen selbst in die Anfrage und öffnest einen Download im Browser.
- Außerhalb des Startordners erreicht der Assistent nichts. Bei SFTP gilt das auch für Verknüpfungen auf dem Server; bei FTP und WebDAV entscheidet der Server, wohin seine Verknüpfungen führen.
- WebDAV meldet sich mit Benutzer und Passwort an (Basic). Server, die nur Digest anbieten, gehen nicht.
