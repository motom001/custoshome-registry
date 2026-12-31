# Docker

Lets your assistant read what Docker runs at home: which containers are up, why one stopped, what its log says, which uses how much memory and CPU, whether every compose stack runs complete, which images take how much room. It only reads, with one exception that is locked until you allow it: removing images no container uses.

CustosHome mounts the Docker socket and passes this package only a fixed list of requests (see [docs/deploy.md](https://github.com/motom001/custoshome/blob/main/docs/deploy.md) of CustosHome); the package itself never gets the socket. There is nothing to enter.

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
| `docker.projects.list`      | compose stacks with the path of their compose file, their containers and which stack is not complete         |
| `docker.projects.compose`   | the compose file of one stack, rebuilt from its containers; names of environment variables only              |
| `docker.volumes.list`       | volumes, their driver and the containers that use them                                                       |
| `docker.networks.list`      | networks with driver, subnet and their running containers                                                    |
| `docker.images.list`        | images with tag, id, size, date and the containers that use them; only the unused ones with `unused: true`   |
| `docker.images.remove`      | removes images no container uses, after a preview; locked until you allow it                                 |
| `docker.system.info`        | Docker version, containers running/paused/stopped, images, CPUs, memory                                      |
| `docker.discovery.findings` | running containers with image, ports, network addresses and domain-like names, for CustosHome's page "Found" |
| `docker.service.items`      | state, reason, running version and image of Docker and every container                                       |
| `docker.service.sensors`    | how many containers run, do not run or report a problem                                                      |

Every tool but `containers.logs` also answers as structured JSON (`data`, the MCP `structuredContent`): the same facts as the text, with sizes in bytes, for programs that work on with them.

## Remove unused images

Old versions pile up with every update. To let your assistant clear them, allow **delete** for `docker.images.remove` under **Rights**, in the row of this tool: allowing the whole package does not open it. Then ask, for example: "Which Docker images does nothing use any more? Remove the ones without a name."

The preview lists every image with name, age and size, and the confirmation removes exactly this list, at most 100 at once. An image of a container, running or stopped, always stays: the package leaves it out, CustosHome refuses it, and nothing is ever forced. That is also why an image with several tags stays. An image with a tag can usually be pulled again; one you built yourself, or an old version without a tag, may be gone for good. The freed space is less than the sizes together, because images share layers.

## Good to know

CustosHome reaches Docker only through its API, not the host's files, so `projects.compose` rebuilds the file from what Docker knows of each container; the original file stays on the host, and the answer names its path.

Logs can contain whatever the containers write. Who may read them decides the rights matrix of CustosHome.
