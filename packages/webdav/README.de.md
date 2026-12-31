# Dateien über WebDAV

Lässt deinen Assistenten mit Dateien auf deinem NAS und deinen Servern arbeiten, über **WebDAV**: „Leg das Dokument auf dem NAS unter Rechnungen ab“, „Was liegt im Ordner Verträge?“, „Hol mir die Stromrechnung vom letzten Jahr“. Eine Verbindung je Server.

## Einrichten

1. Schalte auf dem Server WebDAV ein und leg dort am besten einen eigenen Benutzer an, der nur an den Ordner für den Assistenten darf.
2. Installiere dieses Paket in CustosHome und füg eine Verbindung mit Adresse, Startordner, Benutzer und Passwort hinzu.
3. **Verbindung testen** zeigt, ob CustosHome hineinkommt und wie viele Einträge der Startordner hat.

Ein Server, der sich im Netz meldet, erscheint mit eingetragener Adresse auf der Seite „Gefunden“, wenn das Paket `network_discovery` installiert ist.

## Gut zu wissen

**Nextcloud:** Die Adresse ist `https://cloud.home.example/remote.php/dav/files/<Benutzer>`. Mit zweitem Faktor legst du in Nextcloud unter Einstellungen, Sicherheit ein App-Passwort an.

Hat der Server sein Zertifikat selbst ausgestellt, nennt der Test dessen Fingerabdruck. Vergleiche ihn mit dem Server und trag ihn in den Einstellungen ein; ab dann zählt nur noch dieses Zertifikat.

## Werkzeuge

Sie heißen `webdav.files.<werkzeug>`, mit Rechten je Verbindung.

- **`list`, `read`, `download`** (lesend): für eine neue Verbindung offen. `read` gibt Textdateien bis 1 MB zurück. `download` gibt dem Assistenten eine Adresse von CustosHome, die 10 Minuten und nur für diese eine Datei gilt; wer die Adresse hat, kommt an die Datei.
- **`store`** (anlegen; zum Ersetzen auch ändern): fragt dich jedes Mal und zeigt Name, Größe und Ort. Eine vorhandene Datei wird nur ersetzt, wenn die Anfrage das sagt.
- **`change`** (Ordner anlegen, verschieben, löschen, jeweils ein eigenes Recht): fragt dich vorher. Ein Ordner wird nur gelöscht, wenn er leer ist. Einen Papierkorb gibt es nicht.
- **`edit`** (ändern, ein eigenes Recht): ersetzt genaue Stellen in einer Textdatei, zum Beispiel eine Version in einer Compose-Datei, auch für Programme mit API-Schlüssel. Zeigt dir die geänderten Zeilen und fragt dich jedes Mal. Hat sich die Datei seit dem Lesen geändert, passiert nichts. Ob Besitzer und Rechte der Datei bleiben, entscheidet der Server.

`store`, `change` und `edit` sieht eine neue Verbindung nicht; erlaube sie unter **Rechte**. **Wer Compose-Dateien ändern darf, steuert den ganzen Server:** Nimm dafür eine eigene Verbindung, die nur deren Ordner als Startordner hat, und lass `edit` auf Rückfrage. Dort kannst du auch das Lesen auf Rückfrage stellen.

## Grenzen

- Dateien bis 200 MB. Dein Reverse-Proxy muss `/upload/` und `/download/` durchlassen und Dateien dieser Größe erlauben.
- Die Umgebung des Chats muss die Adresse von CustosHome erreichen dürfen. Darf sie das nicht, ziehst du eine Datei zum Ablegen selbst in die Anfrage und öffnest einen Download im Browser.
- Außerhalb des Startordners erreicht der Assistent nichts. Wohin Verknüpfungen auf dem Server führen, entscheidet der Server.
- Die Anmeldung läuft mit Benutzer und Passwort (Basic). Server, die nur Digest anbieten, gehen nicht.
