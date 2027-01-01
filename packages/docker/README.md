# Docker

Lets your assistant read what Docker runs at home: which containers are up, why one stopped, what its log says, which uses how much memory and CPU, whether every compose stack runs complete, which images take how much room. It only reads, except for what is locked until you allow it: removing images no container uses, and updating a container.

CustosHome mounts the Docker socket and passes this package only a fixed list of requests (see [docs/deploy.md](https://github.com/motom001/custoshome/blob/main/docs/deploy.md) of CustosHome); the package itself never gets the socket. There is nothing to enter.

## Setting

| Setting        | What                                                                                       |
| -------------- | ------------------------------------------------------------------------------------------ |
| Docker address | empty with the socket mounted into CustosHome; only for Docker on another host its address |

Each Docker host is a connection of its own (the package has several instances): the first one reads the socket mounted into CustosHome, every further one gets the read-only address of its host. Each tool then takes `instance`, and the assistant may be allowed some hosts and not others (`docker.@nas.containers.list`).

## Tools

| Tool                        | What it answers                                                                                                                  |
| --------------------------- | -------------------------------------------------------------------------------------------------------------------------------- |
| `docker.containers.list`    | running containers (all with `all: true`) with state, uptime and image                                                           |
| `docker.containers.inspect` | state, health, start, exit code, restarts of one container; no environment variables or labels                                   |
| `docker.containers.logs`    | the last lines of a container's log (default 100, at most 500)                                                                   |
| `docker.containers.stats`   | memory of all running containers; for one container also CPU, network traffic, processes                                         |
| `docker.projects.list`      | compose stacks with the path of their compose file, their containers and which stack is not complete                             |
| `docker.projects.compose`   | the compose file of one stack, rebuilt from its containers; names of environment variables only                                  |
| `docker.volumes.list`       | volumes, their driver and the containers that use them                                                                           |
| `docker.networks.list`      | networks with driver, subnet and their running containers                                                                        |
| `docker.images.list`        | images with tag, id, size, date and the containers that use them; only the unused ones with `unused: true`                       |
| `docker.images.remove`      | removes images no container uses, after a preview; locked until you allow it                                                     |
| `docker.images.pull`        | pulls another version of the image a container uses; locked until you allow it                                                   |
| `docker.containers.replace` | moves a container to it and keeps the old one; locked until you allow it                                                         |
| `docker.containers.restore` | brings the old container back; locked until you allow it                                                                         |
| `docker.containers.forget`  | removes the kept old container; locked until you allow it                                                                        |
| `docker.updates.list`       | which of these steps run, are done or failed, and which old containers are kept                                                  |
| `docker.system.info`        | Docker version, containers running/paused/stopped, images, CPUs, memory                                                          |
| `docker.discovery.findings` | running containers with image, ports, network addresses and domain-like names, for CustosHome's page "Found"                     |
| `docker.service.items`      | state, reason, running version and image of Docker and every container, and who an app says it is (four fixed labels, no others) |
| `docker.service.sensors`    | how many containers run, do not run or report a problem, and which ones; how many images no container uses, and their size       |

Every tool but `containers.logs` also answers as structured JSON (`data`, the MCP `structuredContent`): the same facts as the text, with sizes in bytes, for programs that work on with them.

## Remove unused images

Old versions pile up with every update. To let your assistant clear them, allow **delete** for `docker.images.remove` under **Rights**, in the row of this tool: allowing the whole package does not open it. Then ask, for example: "Which Docker images does nothing use any more? Remove the ones without a name."

The preview lists every image with name, age and size, and the confirmation removes exactly this list, at most 100 at once. An image of a container, running or stopped, always stays: the package leaves it out, CustosHome refuses it, and nothing is ever forced. That is also why an image with several tags stays. An image with a tag can usually be pulled again; one you built yourself, or an old version without a tag, may be gone for good. The freed space is less than the sizes together, because images share layers.

## Update a container

For programs such as DomusVigil, or your assistant. Allow the steps under **Rights**, each in its own row, best set to ask: then every step waits for your yes.

1. `images.pull` fetches another version of the image the container already uses.
2. `containers.replace` moves the container to it. Ports, volumes, networks and variables stay. The old container is kept, stopped, as `<name>-custoshome-old`; if the new one does not start, the old one runs again.
3. When the new version runs well, `containers.forget` removes the old container. If not, `containers.restore` brings it back.

Each step runs in the background, `updates.list` says when it is done. Whether the new version works well, nobody checks for you here. Back up first: data the new version changed do not go back. If the compose file names a fixed version, change it there too, otherwise the next `docker compose up` goes back to it. CustosHome itself and the reverse proxy stay out of reach; more in [docs/deploy.md](https://github.com/motom001/custoshome/blob/main/docs/deploy.md#update-a-container) of CustosHome. It works only for the Docker whose socket is mounted into CustosHome. An image that needs a sign-in at its registry cannot be pulled this way.

## Good to know

A container is found by its exact name or id. A name that does not fit is answered with up to five similar ones, for example `garden.example.org` when somebody asks for `garden`; the package never picks one by itself.

CustosHome reaches Docker only through its API, not the host's files, so `projects.compose` rebuilds the file from what Docker knows of each container; the original file stays on the host, and the answer names its path.

Logs can contain whatever the containers write. Who may read them decides the rights matrix of CustosHome.
