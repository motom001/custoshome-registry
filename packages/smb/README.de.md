# Windows-Freigaben (SMB)

Lässt deinen Assistenten mit Dateien auf deinem NAS und deinen Servern arbeiten, über **SMB**: „Leg das Dokument auf dem NAS unter Rechnungen ab“, „Was liegt im Ordner Verträge?“, „Hol mir die Stromrechnung vom letzten Jahr“. Eine Verbindung je Server.

## Einrichten

1. Leg auf dem NAS oder PC am besten einen eigenen Benutzer an, der nur an die Freigabe für den Assistenten darf.
2. Installiere dieses Paket in CustosHome und füg eine Verbindung mit Server, Freigabe, Startordner, Benutzer und Passwort hinzu. Bei `\\nas\Dokumente\Rechnungen` ist die Freigabe `Dokumente` und der Startordner `/Rechnungen`.
3. **Verbindung testen** zeigt, ob CustosHome hineinkommt und wie viele Einträge der Startordner hat.

Ein Server, der sich im Netz meldet, erscheint mit eingetragener Adresse auf der Seite „Gefunden“, wenn das Paket `network_discovery` installiert ist.

## Gut zu wissen

Die Freigabe jedes NAS, von Windows und von Samba. CustosHome spricht SMB 2.1 bis 3.1.1, signiert alles und verschlüsselt es, wenn der Server das kann (SMB 3); der Test sagt, wenn nicht. Das alte SMB 1 geht nicht, und eine Anmeldung als Gast auch nicht: Eine Freigabe ohne Benutzer lässt sich nicht nutzen.

## Werkzeuge

Sie heißen `smb.files.<werkzeug>`, mit Rechten je Verbindung.

- **`list`, `read`, `download`** (lesend): für eine neue Verbindung offen. `read` gibt Textdateien bis 1 MB zurück. `download` gibt dem Assistenten eine Adresse von CustosHome, die 10 Minuten und nur für diese eine Datei gilt; wer die Adresse hat, kommt an die Datei.
- **`store`** (anlegen; zum Ersetzen auch ändern): fragt dich jedes Mal und zeigt Name, Größe und Ort. Eine vorhandene Datei wird nur ersetzt, wenn die Anfrage das sagt.
- **`change`** (Ordner anlegen, verschieben, löschen, jeweils ein eigenes Recht): fragt dich vorher. Ein Ordner wird nur gelöscht, wenn er leer ist. Einen Papierkorb gibt es nicht.

`store` und `change` sieht eine neue Verbindung nicht; erlaube sie unter **Rechte**. Dort kannst du auch das Lesen auf Rückfrage stellen.

## Grenzen

- Dateien bis 200 MB. Dein Reverse-Proxy muss `/upload/` und `/download/` durchlassen und Dateien dieser Größe erlauben.
- Die Umgebung des Chats muss die Adresse von CustosHome erreichen dürfen. Darf sie das nicht, ziehst du eine Datei zum Ablegen selbst in die Anfrage und öffnest einen Download im Browser.
- Außerhalb des Startordners erreicht der Assistent nichts. Wohin Verknüpfungen auf dem Server führen, entscheidet der Server.
- Die Anmeldung läuft mit Benutzer und Passwort (NTLMv2), nicht mit Kerberos. Ein Server, der nur Kerberos erlaubt, geht nicht.
