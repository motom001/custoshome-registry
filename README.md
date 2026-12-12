# custoshome-registry

The signed package catalogue of [CustosHome](https://github.com/motom001/custoshome). Each package connects one system of a home (Docker, Nginx Proxy Manager, Omada, a NAS, Home Assistant, Homey …) and brings its tools.

**English** · [Deutsch](README.de.md)

## How it works

- Each package lives in its own folder, with a manifest, its texts in English and German, and its code.
- A workflow checks every package, builds the catalogue and signs it. CustosHome installs only packages from a catalogue whose signature it trusts.
- Schema, signature, checks and runner come from `@basis-app/packages`, the same tools every registry of the family uses (Ablago, DomusVox, CustosHome). Only what is special to CustosHome stays here.

## Status

Early planning. There are no packages yet.

## Rules

- Packages start read-only. A tool that changes something must ask before it acts.
- No personal data, ever: no addresses, device IDs, tokens or keys in packages, tests or examples.
- How we work: [AGENTS.md](AGENTS.md).

## Licence

[Apache-2.0](LICENSE)
