# Contributing

**English** · [Deutsch](CONTRIBUTING.de.md)

The working rules are in [AGENTS.md](AGENTS.md) and [basis-app's AGENTS.md](https://github.com/motom001/basis-app/blob/main/AGENTS.md). In short, for issues and pull requests:

## Where an issue stands

Every issue carries GitHub's **issue status** (the field at the top of the issue), not a label:

| Status             | Means                                         | Who sets it                                                     |
| ------------------ | --------------------------------------------- | --------------------------------------------------------------- |
| Draft              | new, still being worked out; no pull requests | every new issue starts here                                     |
| Backlog            | approved and ready to build                   | collaborators only (or a thread, when Thomas approves it there) |
| Todo               | a thread has taken it over and plans it       | that thread                                                     |
| In progress        | being built                                   | whoever opens the draft pull request with `Closes #n`           |
| In review          | done, waits for CI or a review                | whoever marks the pull request "Ready for review"               |
| Done / Not planned | merged or dropped                             | GitHub on merge / the maintainer                                |

So every pull request is opened **as a draft** first, with `Closes #n` in its description. CI refuses a pull request whose issue is still in Draft, and the heavy jobs start only with "Ready for review".

Through the API (for tools and agents): `gh api -X PATCH repos/<owner>/<repo>/issues/<n> -f status="Todo"`; allowed names from `gh api repos/<owner>/<repo>/planning-statuses`; read with `gh api repos/<owner>/<repo>/issues/<n> --jq .status`.

Details: [issue lifecycle](https://github.com/motom001/basis-app/blob/main/docs/guides/issue-lifecycle.md).
