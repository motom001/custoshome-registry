# Docker

Lets your assistant read what Docker runs at home: which containers are up, why one stopped, what its log says, which uses how much memory and CPU, whether every compose stack runs complete, which images take how much room. It changes nothing: every tool only reads.

CustosHome reaches Docker only through a read-only socket proxy (see [docs/deploy.md](https://github.com/motom001/custoshome/blob/main/docs/deploy.md) of CustosHome); this package never gets the Docker socket.

## Setting

| Setting      | What                                                                                 |
| ------------ | ------------------------------------------------------------------------------------ |
| Socket proxy | address of the proxy, with the compose file of CustosHome `http://docker-proxy:2375` |

## Tools

| Tool                        | What it answers                                                                                |
| --------------------------- | ---------------------------------------------------------------------------------------------- |
| `docker.containers.list`    | running containers (all with `all: true`) with state, uptime and image                         |
| `docker.containers.inspect` | state, health, start, exit code, restarts of one container; no environment variables or labels |
| `docker.containers.logs`    | the last lines of a container's log (default 100, at most 500)                                 |
| `docker.containers.stats`   | memory of all running containers; for one container also CPU, network traffic, processes       |
| `docker.projects.list`      | compose stacks with their services and which stack is not complete                             |
| `docker.volumes.list`       | volumes, their driver and the containers that use them                                         |
| `docker.networks.list`      | networks with driver, subnet and their running containers                                      |
| `docker.images.list`        | images with tag, size and date                                                                 |
| `docker.system.info`        | Docker version, containers running/paused/stopped, images, CPUs, memory                        |

Logs can contain whatever the containers write. Who may read them decides the rights matrix of CustosHome.

## Deutsch

Lässt deinen Assistenten lesen, was Docker zu Hause laufen lässt: welche Container laufen, warum einer stehen geblieben ist, was in seinem Log steht, wer wie viel Speicher und CPU braucht, ob jeder Compose-Stack vollständig läuft und welche Images wie viel Platz brauchen. Es ändert nichts: Jedes Werkzeug liest nur.

CustosHome erreicht Docker nur über einen lesenden Socket-Proxy (siehe [docs/deploy.de.md](https://github.com/motom001/custoshome/blob/main/docs/deploy.de.md) von CustosHome); dieses Paket bekommt nie den Docker-Socket.

Einstellung **Socket-Proxy**: Adresse des Proxys, mit der Compose-Datei von CustosHome `http://docker-proxy:2375`.

Werkzeuge: Container auflisten, Container anzeigen (ohne Umgebungsvariablen und Labels), Log eines Containers lesen (Standard 100, höchstens 500 Zeilen), Ressourcen der Container (Speicher, für einen Container auch CPU, Netzwerk, Prozesse), Compose-Stacks auflisten, Volumes auflisten, Netzwerke auflisten, Images auflisten, Docker-Überblick. Logs können alles enthalten, was die Container schreiben; wer sie lesen darf, entscheidet die Rechte-Matrix von CustosHome.
