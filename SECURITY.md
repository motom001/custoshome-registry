# Security policy

**English** · [Deutsch](SECURITY.de.md)

## Report a vulnerability

Please **do not open a public issue** for a security problem. Report it privately through GitHub: **Security → Report a vulnerability** in this repository ([private vulnerability reporting](https://github.com/motom001/custoshome-registry/security/advisories/new)). Reports in English or German are welcome.

Helpful: the affected version, steps to reproduce, and what someone could achieve with it. We confirm a report within **3 days**, fix it in a patch release and name it in the release notes once the fix is out.

**No rewards.** This project is maintained by one person in their spare time and has no bug bounty programme. We do not pay money or give rewards in kind for reports. If you like, we credit you in the release notes or the advisory. We do not answer requests that make a payment a condition.

If you committed a secret or personal data by accident, say so right away: rotate the secret first, removing it from the history comes second.

## Supported versions

The CustosHome registry is a preview before 1.0. Fixes go into the newest version only; please update before you report.

## What is checked automatically

| What                             | With                                                       | When                                                   |
| -------------------------------- | ---------------------------------------------------------- | ------------------------------------------------------ |
| Our code (TypeScript, workflows) | CodeQL (`security-extended`)                               | every ready pull request, every push to `main`, weekly |
| Libraries                        | Dependabot alerts and updates, `npm audit` from level high | every pull request, weekly                             |
| Licences of all dependencies     | licence check (Apache-2.0 compatible)                      | every push with code                                   |
| Secrets (tokens, passwords)      | secret scanning with push protection                       | every push                                             |

Findings appear under **Security** in this repository (visible to people with write access).

## Verify a package

The catalogue is signed when it is published, and the app checks the signature and the SHA-256 of every archive before it installs anything.
