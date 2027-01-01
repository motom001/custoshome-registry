# Changelog

## 0.13.1

- Any container but CustosHome itself can be updated, the reverse proxy too. Locked tools open in their own row under Rights or in one above it, for the whole package. It needs the CustosHome image of the same day or newer.

## 0.13.0

- `service.sensors` says how many images no container uses (`docker:images_unused`), counted like `images.list` with `unused: true`, and names the 20 largest with size and date. `docker:images_unused_size` is their size together in GB; removing them frees less, because images share layers. Neither has a normal range: unused images are no fault.

## 0.12.0

- `service.items` passes on the labels by which an app says who it is (`labels`): `de.basis-app.schema`, `de.basis-app.id`, `org.opencontainers.image.title` and `org.opencontainers.image.source`, unchanged and only those that are set. Never any other label, because labels can hold secrets. When the answer would be too large, it comes without labels.

## 0.11.0

- `service.sensors` names the containers behind its numbers (`affected`): which do not run and which report a problem, each with what Docker says about it. The ids are those of `service.items`.

## 0.10.0

- A container name that does not fit is answered with up to five that were probably meant, so nobody has to list all containers first: by name, compose service, stack or image, and with a typo. It holds for `containers.inspect`, `containers.logs`, `containers.stats` and the steps of an update, which never pick a container by themselves.

## 0.9.0

- Update a container in narrow steps: `images.pull`, `containers.replace`, `containers.restore`, `containers.forget`, and `updates.list` for the state. Only to another version of the same image, with every other setting unchanged and the old container kept. Each step is locked until you allow it in its own row under Rights. It needs the CustosHome image of the same day or newer, with the Docker socket mounted.
- `service.items` and `service.sensors` leave out the old container an update keeps.

## 0.8.0

- New tools `service.items` and `service.sensors`: the state, the reason and the running version of Docker and every container, and what helps (`contents/service.yaml`), for programs that watch a home. A container keeps its id when it is made anew. It needs the CustosHome image of the same day or newer.

## 0.7.1

- `images.remove` is decided in one place, under Rights: locked for AI assistants until you allow **delete** in the row of this tool; allowing the whole package does not open it. The variable `CUSTOSHOME_DOCKER_REMOVE_IMAGES` is gone; it needs the CustosHome image of the same day or newer.

## 0.7.0

- New tool `images.remove`: removes images no container uses, after a preview with name, age and size of each and your confirmation. Off by default: switch it on with `CUSTOSHOME_DOCKER_REMOVE_IMAGES=on` in the compose file of CustosHome.
- `images.list` names the containers that use an image, running or stopped, says how much the unused ones take together, and lists only those with `unused: true`. An image without a tag names the repository it came from.

## 0.6.1

- An answer that says why a tool could not do its job (a refused sign-in, a system that cannot be reached, an input that does not fit) is marked as failed: the assistant sees an error, and the connection test shows it red.

## 0.6.0

- New tool `projects.compose`: the compose file of a stack, rebuilt from its containers (image, state, restart policy, depends_on, networks, ports, volumes, names of environment variables; never their values), with the path of the original file on the Docker host.
- `projects.list` names the compose file of every stack and the image of each container.
- Every tool but `containers.logs` also answers as structured JSON (`data`), like `discovery.findings`.

## 0.5.1

- Every tool has a German description too; the German catalogue page shows it instead of the English one.

## 0.5.0

- A container on the host network (`network_mode: host`) lists no ports. `discovery.findings` now names the TCP ports its image exposes, so CustosHome tries the host's address instead of a public domain.

## 0.4.1

- The description and the changes come in German too (`README.de.md`, `CHANGELOG.de.md`); CustosHome shows them when its interface is German.

## 0.4.0

- `discovery.findings` also names, per container, its state, network mode, addresses on Docker networks, unpublished ports and domain-like names (container name, `VIRTUAL_HOST`, Traefik `Host`), so CustosHome finds an address that really answers instead of `127.0.0.1`.
- `containers.inspect` shows the network mode, the address on each network and the port mapping with protocol.

## 0.3.0

- New tool `discovery.findings`: the running containers with image and published ports, so CustosHome's page "Found" suggests the matching packages (Ablago, Nginx Proxy Manager …).

## 0.2.1

- The address is optional: with the Docker socket mounted into CustosHome there is nothing to enter.

## 0.2.0

- New tools: resources of containers (memory, for one container also CPU, network, processes), compose stacks, volumes, networks. Still read only.

## 0.1.0

- First version: list and show containers, read their logs, list images, Docker overview. Read only.
