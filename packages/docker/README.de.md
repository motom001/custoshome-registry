# Docker

Lässt deinen Assistenten lesen, was Docker zu Hause laufen lässt: welche Container laufen, warum einer stehen geblieben ist, was in seinem Log steht, welcher wie viel Speicher und CPU braucht, ob jeder Compose-Stack vollständig läuft und welche Images wie viel Platz brauchen. Es ändert nichts: Jedes Werkzeug liest nur.

CustosHome mountet den Docker-Socket und reicht diesem Paket nur eine feste Liste lesender Anfragen weiter (siehe [docs/deploy.de.md](https://github.com/motom001/custoshome/blob/main/docs/deploy.de.md) von CustosHome); das Paket selbst bekommt den Socket nie. Einzutragen ist nichts.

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
| `docker.projects.list`      | Compose-Stacks mit ihren Diensten und welcher Stack nicht vollständig ist                                                                           |
| `docker.volumes.list`       | Volumes, ihr Treiber und die Container, die sie nutzen                                                                                              |
| `docker.networks.list`      | Netzwerke mit Treiber, Subnetz und ihren laufenden Containern                                                                                       |
| `docker.images.list`        | Images mit Tag, Größe und Datum                                                                                                                     |
| `docker.system.info`        | Docker-Version, Container laufend/pausiert/gestoppt, Images, CPUs, Speicher                                                                         |
| `docker.discovery.findings` | laufende Container mit Image, Ports, Adressen in den Docker-Netzen und Namen, die wie eine Domain aussehen, für die Seite „Gefunden“ von CustosHome |

Logs können alles enthalten, was die Container schreiben. Wer sie lesen darf, entscheidet die Rechte-Matrix von CustosHome.
