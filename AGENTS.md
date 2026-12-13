# Working rules for custoshome-registry

**English** · [Deutsch](AGENTS.de.md)

The rules of the family hold here: [basis-app/AGENTS.md](https://github.com/motom001/basis-app/blob/main/AGENTS.md) (language, commits and pull requests, issues, personas, releases, never personal data, costs, shared base). This file adds only what is special to this repository.

## Special to this repository

- What more than one app needs goes into `basis-app` as a package, not here.
- Personas, labels and milestones follow once the first issues are written.
- A package that needs something new of CustosHome (a content kind, a host function such as `net_header`) goes out only after the CustosHome image that offers it is published (`ghcr.io/motom001/custoshome:next`). The order: CustosHome first (with the newer `@basis-app/packages`, or the kind in `registry.yaml`), then the registry. `npm run check` enforces it (`scripts/published-app.mjs`).
