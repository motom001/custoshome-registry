# Docker

Lässt deinen Assistenten lesen, was Docker zu Hause laufen lässt: welche Container laufen, warum einer stehen geblieben ist, was in seinem Log steht, welcher wie viel Speicher und CPU braucht, ob jeder Compose-Stack vollständig läuft und welche Images wie viel Platz brauchen. Es liest nur, mit einer Ausnahme, die gesperrt ist, bis du sie erlaubst: Images löschen, die kein Container nutzt.

CustosHome mountet den Docker-Socket und reicht diesem Paket nur eine feste Liste von Anfragen weiter (siehe [docs/deploy.de.md](https://github.com/motom001/custoshome/blob/main/docs/deploy.de.md) von CustosHome); das Paket selbst bekommt den Socket nie. Einzutragen ist nichts.

## Einstellung

| Einstellung    | Was                                                                                                     |
| -------------- | ------------------------------------------------------------------------------------------------------- |
| Docker-Adresse | leer, wenn der Socket in CustosHome gemountet ist; nur für Docker auf einem anderen Host dessen Adresse |

Jeder Docker-Host ist eine eigene Verbindung (das Paket hat mehrere Instanzen): Die erste liest den in CustosHome gemounteten Socket, jede weitere bekommt die lesende Adresse ihres Hosts. Jedes Werkzeug nimmt dann `instance`, und der Assistent kann einzelne Hosts erlaubt bekommen und andere nicht (`docker.@nas.containers.list`).

## Werkzeuge

| Werkzeug                    | Was es beantwortet                                                                                                                                  |
| --------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------- |
| `docker.containers.list`    | laufende Container (alle mit `all: true`) mit Zustand, Laufzeit und Image                                                                           |
| `docker.containers.inspect` | Zustand, Health, Start, Exit-Code, Neustarts, Netzwerkmodus, Adressen und Ports eines Containers; keine Umgebungsvariablen oder Labels              |
| `docker.containers.logs`    | die letzten Zeilen des Logs eines Containers (Standard 100, höchstens 500)                                                                          |
| `docker.containers.stats`   | Speicher aller laufenden Container; für einen Container auch CPU, Netzwerkverkehr, Prozesse                                                         |
| `docker.projects.list`      | Compose-Stacks mit dem Pfad ihrer Compose-Datei, ihren Containern und welcher Stack nicht vollständig ist                                           |
| `docker.projects.compose`   | die Compose-Datei eines Stacks, aus seinen Containern nachgebaut; von Umgebungsvariablen nur die Namen                                              |
| `docker.volumes.list`       | Volumes, ihr Treiber und die Container, die sie nutzen                                                                                              |
| `docker.networks.list`      | Netzwerke mit Treiber, Subnetz und ihren laufenden Containern                                                                                       |
| `docker.images.list`        | Images mit Tag, Kennung, Größe, Datum und den Containern, die sie nutzen; mit `unused: true` nur die ungenutzten                                    |
| `docker.images.remove`      | löscht Images, die kein Container nutzt, nach einer Vorschau; gesperrt, bis du es erlaubst                                                          |
| `docker.system.info`        | Docker-Version, Container laufend/pausiert/gestoppt, Images, CPUs, Speicher                                                                         |
| `docker.discovery.findings` | laufende Container mit Image, Ports, Adressen in den Docker-Netzen und Namen, die wie eine Domain aussehen, für die Seite „Gefunden“ von CustosHome |
| `docker.service.items`      | zustand, Grund, laufende Version und Image von Docker und jedem Container                                                                           |
| `docker.service.sensors`    | wie viele Container laufen, nicht laufen oder ein Problem melden                                                                                    |

Jedes Werkzeug außer `containers.logs` antwortet auch als strukturiertes JSON (`data`, in MCP `structuredContent`): dieselben Angaben wie der Text, Größen in Bytes, für Programme, die damit weiterarbeiten.

## Ungenutzte Images löschen

Mit jedem Update bleiben alte Stände liegen. Damit dein Assistent sie aufräumen kann, erlaube unter **Berechtigungen** das **Löschen** für `docker.images.remove`, in der Zeile dieses Werkzeugs: Das ganze Paket zu erlauben öffnet es nicht. Dann frag zum Beispiel: „Welche Docker-Images nutzt nichts mehr? Lösch die ohne Namen.“

Die Vorschau nennt jedes Image mit Name, Alter und Größe, und die Bestätigung löscht genau diese Liste, höchstens 100 auf einmal. Das Image eines Containers, laufend oder gestoppt, bleibt immer: Das Paket lässt es aus, CustosHome weist es ab, und erzwungen wird nie etwas. Deshalb bleibt auch ein Image mit mehreren Tags. Ein Image mit Tag lässt sich meist neu laden; ein selbst gebautes oder ein alter Stand ohne Tag kann endgültig weg sein. Frei wird weniger als die Größen zusammen, weil sich Images Schichten teilen.

## Gut zu wissen

CustosHome erreicht Docker nur über seine API, nicht über die Dateien des Hosts. Darum baut `projects.compose` die Datei aus dem nach, was Docker über jeden Container weiß; die Originaldatei bleibt auf dem Host, die Antwort nennt ihren Pfad.

Logs können alles enthalten, was die Container schreiben. Wer sie lesen darf, entscheidet die Rechte-Matrix von CustosHome.
