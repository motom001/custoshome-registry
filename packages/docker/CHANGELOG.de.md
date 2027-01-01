# Änderungen

## 0.13.1

- Aktualisieren lässt sich jeder Container außer CustosHome selbst, auch der Reverse Proxy. Gesperrte Werkzeuge öffnen sich unter Berechtigungen in ihrer eigenen Zeile oder weiter oben für das ganze Paket. Es braucht das CustosHome-Image vom selben Tag oder neuer.

## 0.13.0

- `service.sensors` nennt, wie viele Images kein Container nutzt (`docker:images_unused`), gezählt wie in `images.list` mit `unused: true`, und die 20 größten davon mit Größe und Datum. `docker:images_unused_size` ist ihre Größe zusammen in GB; beim Löschen wird weniger frei, weil Images Schichten teilen. Beide haben keinen Normalbereich, denn ungenutzte Images sind keine Störung.

## 0.12.0

- `service.items` gibt die Etiketten weiter, mit denen eine App sagt, wer sie ist (`labels`): `de.basis-app.schema`, `de.basis-app.id`, `org.opencontainers.image.title` und `org.opencontainers.image.source`, unverändert und nur, wenn sie gesetzt sind. Nie ein anderes Etikett, denn Etiketten können Geheimnisse enthalten. Würde die Antwort zu groß, kommt sie ohne Etiketten.

## 0.11.0

- `service.sensors` nennt die Container hinter seinen Zahlen (`affected`): welche nicht laufen und welche ein Problem melden, jeweils mit dem, was Docker dazu sagt. Die Kennungen sind die aus `service.items`.

## 0.10.0

- Auf einen Containernamen, den es nicht gibt, folgen bis zu fünf, die wohl gemeint waren; niemand muss dafür erst alle Container auflisten. Gesucht wird nach Name, Compose-Dienst, Stack und Image, auch bei Tippfehlern. Das gilt für `containers.inspect`, `containers.logs`, `containers.stats` und die Schritte eines Updates, die nie selbst einen Container aussuchen.

## 0.9.0

- Einen Container in engen Schritten aktualisieren: `images.pull`, `containers.replace`, `containers.restore`, `containers.forget` und `updates.list` für den Stand. Nur auf eine andere Version desselben Images, alle übrigen Einstellungen bleiben, der alte Container wird aufgehoben. Jeder Schritt ist gesperrt, bis du ihn unter Berechtigungen in seiner eigenen Zeile erlaubst. Nötig ist das CustosHome-Image vom selben Tag oder ein neueres, mit gemountetem Docker-Socket.
- `service.items` und `service.sensors` lassen den alten Container weg, den ein Update aufhebt.

## 0.8.0

- Neue Werkzeuge `service.items` und `service.sensors`: Zustand, Grund und laufende Version von Docker und jedem Container, und was hilft (`contents/service.yaml`), für Programme, die einen Haushalt überwachen. Ein Container behält seine Kennung, wenn er neu angelegt wird. Nötig ist das CustosHome-Image vom selben Tag oder ein neueres.

## 0.7.1

- Über `images.remove` entscheidet nur noch eine Stelle, die Berechtigungen: für KI-Assistenten gesperrt, bis du in der Zeile dieses Werkzeugs das **Löschen** erlaubst; das ganze Paket zu erlauben öffnet es nicht. Die Variable `CUSTOSHOME_DOCKER_REMOVE_IMAGES` entfällt; nötig ist das CustosHome-Image vom selben Tag oder ein neueres.

## 0.7.0

- Neues Werkzeug `images.remove`: löscht Images, die kein Container nutzt, nach einer Vorschau mit Name, Alter und Größe jedes einzelnen und deiner Bestätigung. Ab Werk aus: Eingeschaltet wird es mit `CUSTOSHOME_DOCKER_REMOVE_IMAGES=on` in der Compose-Datei von CustosHome.
- `images.list` nennt die Container, die ein Image nutzen, laufend oder gestoppt, sagt, wie viel die ungenutzten zusammen belegen, und listet mit `unused: true` nur diese. Ein Image ohne Tag nennt das Repository, aus dem es kam.

## 0.6.1

- Eine Antwort, die sagt, warum ein Werkzeug seine Aufgabe nicht erledigen konnte (abgelehnte Anmeldung, System nicht erreichbar, unpassende Eingabe), ist als fehlgeschlagen markiert: Der Assistent sieht einen Fehler, und der Verbindungstest zeigt sie rot.

## 0.6.0

- Neues Werkzeug `projects.compose`: die Compose-Datei eines Stacks, aus seinen Containern nachgebaut (Image, Zustand, Neustart-Regel, depends_on, Netzwerke, Ports, Volumes, Namen der Umgebungsvariablen, nie ihre Werte), mit dem Pfad der Originaldatei auf dem Docker-Host.
- `projects.list` nennt die Compose-Datei jedes Stacks und das Image jedes Containers.
- Jedes Werkzeug außer `containers.logs` antwortet auch als strukturiertes JSON (`data`), wie `discovery.findings`.

## 0.5.1

- Jedes Werkzeug hat auch eine deutsche Beschreibung; die deutsche Katalogseite zeigt sie statt der englischen.

## 0.5.0

- Ein Container im Host-Netz (`network_mode: host`) nennt keine Ports. `discovery.findings` nennt jetzt die TCP-Ports, die sein Image freigibt, damit CustosHome die Adresse des Hosts probiert statt einer öffentlichen Domain.

## 0.4.1

- Beschreibung und Änderungen gibt es jetzt auch auf Deutsch (`README.de.md`, `CHANGELOG.de.md`); CustosHome zeigt sie, wenn seine Oberfläche deutsch ist.

## 0.4.0

- `discovery.findings` nennt je Container auch Zustand, Netzwerkmodus, Adressen in Docker-Netzen, nicht veröffentlichte Ports und Namen, die wie eine Domain aussehen (Containername, `VIRTUAL_HOST`, Traefik-`Host`), damit CustosHome eine Adresse findet, die wirklich antwortet, statt `127.0.0.1`.
- `containers.inspect` zeigt den Netzwerkmodus, die Adresse in jedem Netz und die Port-Zuordnung mit Protokoll.

## 0.3.0

- Neues Werkzeug `discovery.findings`: die laufenden Container mit Image und veröffentlichten Ports, damit die Seite „Gefunden“ von CustosHome die passenden Pakete vorschlägt (Ablago, Nginx Proxy Manager …).

## 0.2.1

- Die Adresse ist freiwillig: Mit dem in CustosHome gemounteten Docker-Socket ist nichts einzutragen.

## 0.2.0

- Neue Werkzeuge: Ressourcen der Container (Speicher, für einen Container auch CPU, Netzwerk, Prozesse), Compose-Stacks, Volumes, Netzwerke. Weiter nur lesend.

## 0.1.0

- Erste Version: Container auflisten und anzeigen, ihre Logs lesen, Images auflisten, Docker-Überblick. Nur lesend.
