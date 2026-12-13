# Docker

Lets your assistant read what Docker runs at home: which containers are up, why one stopped, what its log says, which uses how much memory and CPU, whether every compose stack runs complete, which images take how much room. It changes nothing: every tool only reads.

CustosHome mounts the Docker socket and passes this package only a fixed list of reading requests (see [docs/deploy.md](https://github.com/motom001/custoshome/blob/main/docs/deploy.md) of CustosHome); the package itself never gets the socket. There is nothing to enter.

## Setting

| Setting        | What                                                                                       |
| -------------- | ------------------------------------------------------------------------------------------ |
| Docker address | empty with the socket mounted into CustosHome; only for Docker on another host its address |

Each Docker host is a connection of its own (the package has several instances): the first one reads the socket mounted into CustosHome, every further one gets the read-only address of its host. Each tool then takes `instance`, and the assistant may be allowed some hosts and not others (`docker.@nas.containers.list`).

## Tools

| Tool                        | What it answers                                                                                              |
| --------------------------- | ------------------------------------------------------------------------------------------------------------ |
| `docker.containers.list`    | running containers (all with `all: true`) with state, uptime and image                                       |
| `docker.containers.inspect` | state, health, start, exit code, restarts of one container; no environment variables or labels               |
| `docker.containers.logs`    | the last lines of a container's log (default 100, at most 500)                                               |
| `docker.containers.stats`   | memory of all running containers; for one container also CPU, network traffic, processes                     |
| `docker.projects.list`      | compose stacks with their services and which stack is not complete                                           |
| `docker.volumes.list`       | volumes, their driver and the containers that use them                                                       |
| `docker.networks.list`      | networks with driver, subnet and their running containers                                                    |
| `docker.images.list`        | images with tag, size and date                                                                               |
| `docker.system.info`        | Docker version, containers running/paused/stopped, images, CPUs, memory                                      |
| `docker.discovery.findings` | running containers with image, ports, network addresses and domain-like names, for CustosHome's page "Found" |

Logs can contain whatever the containers write. Who may read them decides the rights matrix of CustosHome.
