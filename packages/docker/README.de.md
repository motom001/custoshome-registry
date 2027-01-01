# Docker

Lässt deinen Assistenten lesen, was Docker zu Hause laufen lässt: welche Container laufen, warum einer stehen geblieben ist, was in seinem Log steht, welcher wie viel Speicher und CPU braucht, ob jeder Compose-Stack vollständig läuft und welche Images wie viel Platz brauchen. Es liest nur, bis auf das, was gesperrt ist, bis du es erlaubst: Images löschen, die kein Container nutzt, und einen Container aktualisieren.

CustosHome mountet den Docker-Socket und reicht diesem Paket nur eine feste Liste von Anfragen weiter (siehe [docs/deploy.de.md](https://github.com/motom001/custoshome/blob/main/docs/deploy.de.md) von CustosHome); das Paket selbst bekommt den Socket nie. Einzutragen ist nichts.

## Einstellung

| Einstellung    | Was                                                                                                     |
| -------------- | ------------------------------------------------------------------------------------------------------- |
| Docker-Adresse | leer, wenn der Socket in CustosHome gemountet ist; nur für Docker auf einem anderen Host dessen Adresse |

Jeder Docker-Host ist eine eigene Verbindung (das Paket hat mehrere Instanzen): Die erste liest den in CustosHome gemounteten Socket, jede weitere bekommt die lesende Adresse ihres Hosts. Jedes Werkzeug nimmt dann `instance`, und der Assistent kann einzelne Hosts erlaubt bekommen und andere nicht (`docker.@nas.containers.list`).

## Werkzeuge

| Werkzeug                    | Was es beantwortet                                                                                                                                        |
| --------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `docker.containers.list`    | laufende Container (alle mit `all: true`) mit Zustand, Laufzeit und Image                                                                                 |
| `docker.containers.inspect` | Zustand, Health, Start, Exit-Code, Neustarts, Netzwerkmodus, Adressen und Ports eines Containers; keine Umgebungsvariablen oder Labels                    |
| `docker.containers.logs`    | die letzten Zeilen des Logs eines Containers (Standard 100, höchstens 500)                                                                                |
| `docker.containers.stats`   | Speicher aller laufenden Container; für einen Container auch CPU, Netzwerkverkehr, Prozesse                                                               |
| `docker.projects.list`      | Compose-Stacks mit dem Pfad ihrer Compose-Datei, ihren Containern und welcher Stack nicht vollständig ist                                                 |
| `docker.projects.compose`   | die Compose-Datei eines Stacks, aus seinen Containern nachgebaut; von Umgebungsvariablen nur die Namen                                                    |
| `docker.volumes.list`       | Volumes, ihr Treiber und die Container, die sie nutzen                                                                                                    |
| `docker.networks.list`      | Netzwerke mit Treiber, Subnetz und ihren laufenden Containern                                                                                             |
| `docker.images.list`        | Images mit Tag, Kennung, Größe, Datum und den Containern, die sie nutzen; mit `unused: true` nur die ungenutzten                                          |
| `docker.images.remove`      | löscht Images, die kein Container nutzt, nach einer Vorschau; gesperrt, bis du es erlaubst                                                                |
| `docker.images.pull`        | lädt eine andere Version des Images, das ein Container nutzt; gesperrt, bis du es erlaubst                                                                |
| `docker.containers.replace` | stellt einen Container darauf um und hebt den alten auf; gesperrt, bis du es erlaubst                                                                     |
| `docker.containers.restore` | holt den alten Container zurück; gesperrt, bis du es erlaubst                                                                                             |
| `docker.containers.forget`  | entfernt den aufgehobenen alten Container; gesperrt, bis du es erlaubst                                                                                   |
| `docker.updates.list`       | welche dieser Schritte laufen, fertig oder fehlgeschlagen sind und welche alten Container aufgehoben sind                                                 |
| `docker.system.info`        | Docker-Version, Container laufend/pausiert/gestoppt, Images, CPUs, Speicher                                                                               |
| `docker.discovery.findings` | laufende Container mit Image, Ports, Adressen in den Docker-Netzen und Namen, die wie eine Domain aussehen, für die Seite „Gefunden“ von CustosHome       |
| `docker.service.items`      | Zustand, Grund, laufende Version und Image von Docker und jedem Container, und wer eine App nach eigener Angabe ist (vier feste Etiketten, keine anderen) |
| `docker.service.sensors`    | wie viele Container laufen, nicht laufen oder ein Problem melden, und welche das sind; wie viele Images kein Container nutzt, und ihre Größe              |

Jedes Werkzeug außer `containers.logs` antwortet auch als strukturiertes JSON (`data`, in MCP `structuredContent`): dieselben Angaben wie der Text, Größen in Bytes, für Programme, die damit weiterarbeiten.

## Ungenutzte Images löschen

Mit jedem Update bleiben alte Stände liegen. Damit dein Assistent sie aufräumen kann, erlaube unter **Berechtigungen** das **Löschen** für `docker.images.remove`, in der Zeile dieses Werkzeugs: Das ganze Paket zu erlauben öffnet es nicht. Dann frag zum Beispiel: „Welche Docker-Images nutzt nichts mehr? Lösch die ohne Namen.“

Die Vorschau nennt jedes Image mit Name, Alter und Größe, und die Bestätigung löscht genau diese Liste, höchstens 100 auf einmal. Das Image eines Containers, laufend oder gestoppt, bleibt immer: Das Paket lässt es aus, CustosHome weist es ab, und erzwungen wird nie etwas. Deshalb bleibt auch ein Image mit mehreren Tags. Ein Image mit Tag lässt sich meist neu laden; ein selbst gebautes oder ein alter Stand ohne Tag kann endgültig weg sein. Frei wird weniger als die Größen zusammen, weil sich Images Schichten teilen.

## Einen Container aktualisieren

Für Programme wie DomusVigil oder deinen Assistenten. Erlaube die Schritte unter **Berechtigungen**, jeden in seiner eigenen Zeile, am besten mit Rückfrage: Dann wartet jeder Schritt auf dein Ja.

1. `images.pull` lädt eine andere Version des Images, das der Container schon nutzt.
2. `containers.replace` stellt den Container darauf um. Ports, Volumes, Netzwerke und Variablen bleiben. Der alte Container wird gestoppt und als `<Name>-custoshome-old` aufgehoben; startet der neue nicht, läuft der alte wieder.
3. Läuft die neue Version gut, entfernt `containers.forget` den alten Container. Wenn nicht, holt `containers.restore` ihn zurück.

Jeder Schritt läuft im Hintergrund, `updates.list` sagt, wann er fertig ist. Ob die neue Version gut funktioniert, prüft hier niemand für dich. Sichere vorher: Daten, die die neue Version geändert hat, gehen nicht mit zurück. Steht in der Compose-Datei eine feste Version, ändere sie auch dort, sonst stellt das nächste `docker compose up` sie wieder her. CustosHome selbst und der Reverse Proxy bleiben außer Reichweite; mehr dazu in [docs/deploy.de.md](https://github.com/motom001/custoshome/blob/main/docs/deploy.de.md#einen-container-aktualisieren) von CustosHome. Das geht nur mit dem Docker, dessen Socket in CustosHome gemountet ist. Ein Image, für das man sich bei seiner Registry anmelden muss, lässt sich so nicht laden.

## Gut zu wissen

Ein Container wird über seinen genauen Namen oder seine Kennung gefunden. Auf einen Namen, den es nicht gibt, folgen bis zu fünf ähnliche, zum Beispiel `garden.example.org`, wenn jemand nach `garden` fragt; das Paket sucht nie selbst einen aus.

CustosHome erreicht Docker nur über seine API, nicht über die Dateien des Hosts. Darum baut `projects.compose` die Datei aus dem nach, was Docker über jeden Container weiß; die Originaldatei bleibt auf dem Host, die Antwort nennt ihren Pfad.

Logs können alles enthalten, was die Container schreiben. Wer sie lesen darf, entscheidet die Rechte-Matrix von CustosHome.
