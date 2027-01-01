# GitHub

Lets your assistant read the security alerts and discussions of the GitHub repositories you list: code scanning alerts (CodeQL, Trivy …) with rule, place and history, Dependabot alerts with the affected and the fixed version, discussions with all comments and replies, and repository security advisories. It can comment in a discussion, reply, edit your own comments, edit security advisories, and, where you allow it, set security features, rulesets and GitHub Pages; every text is shown to you first and sent only after you confirmed it.

## What it never does

- **Reach another repository.** Only those of the settings, whatever the token could reach. Everything else is refused before GitHub is asked.
- **Ask for a secret.** Secret scanning alerts can hold keys in plain text. The package asks GitHub to leave them out every time, and passes on only how many there are. Without the token right for these alerts it learns nothing about them.
- **Delete anything, or run a free query.** Every request to GitHub is written in the package; there is no tool for REST or GraphQL of one's own.
- **Show the token.** CustosHome keeps it sealed, hands it only to the package's code, and masks it in the request log.

## Setting up

1. On GitHub open **Settings → Developer settings → Personal access tokens → Fine-grained tokens → [Generate new token](https://github.com/settings/personal-access-tokens/new)**.
2. Choose the owner of the repositories, an end date, and **Only select repositories** with the ones you want.
3. Under **Repository permissions** set:

   | Right                          | Access         | For                                                                                                                                                                  |
   | ------------------------------ | -------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
   | Code scanning alerts           | Read           | the code scanning tools, and watching the alerts (`service.items`, `service.security`); **Read and write** only if alerts may be dismissed                           |
   | Dependabot alerts              | Read           | the Dependabot tools                                                                                                                                                 |
   | Pull requests                  | Read           | counting open pull requests (`service.sensors`)                                                                                                                      |
   | Issues                         | Read           | counting open and new issues (`service.sensors`)                                                                                                                     |
   | Discussions                    | Read and write | reading and commenting; **Read** is enough when the assistant is not to write there                                                                                  |
   | Repository security advisories | Read and write | the tools for security advisories, also for drafts; **Read** is enough when the assistant is not to edit them, leave it off when you do not need them                |
   | Administration                 | Read and write | only in a second connection (below): changing security features, rulesets and Pages; **Read** shows the state of the security features                               |
   | Pages                          | Read and write | only there: changing Pages; **Read** shows its settings                                                                                                              |
   | Secret scanning alerts         | Read           | optional: counting these alerts (`service.items`, `service.security`). With this right the token itself could also read the secrets; the package never asks for them |
   | Code quality                   | Read           | optional: counting its findings (`service.security`)                                                                                                                 |

   GitHub adds **Metadata: Read** by itself.

4. In CustosHome open the package and set:

| Setting                               | What                                                                          |
| ------------------------------------- | ----------------------------------------------------------------------------- |
| Fine-grained token                    | the token from step 3 (starts with `github_pat_`; classic tokens are refused) |
| Allowed repositories                  | one per line, such as `example-owner/example-app`, or its address; at most 50 |
| Warn before the token ends (days)     | 14 unless set                                                                 |
| Allow dismissing and reopening alerts | off unless you switch it on                                                   |

Save, then press **Test connection** below the settings (the button appears after the first save). It shows what the token can read in each repository and when it ends.

**Several connections:** a fine-grained token belongs to one owner. For another owner, or for repositories with other rights, add a further connection in the tab "Connections". Each has its own token and its own list, and its own rights under **Rights**.

### Good practice: a second connection for far-reaching rights

Changing security features, rulesets and Pages needs the token right **Administration: Read and write**. With it a token could also delete a repository or let others in. This package has no request for that, but whoever gets hold of the token could do it. So keep the token of everyday work small, and give far-reaching rights to a connection of their own that you open only when you need it.

1. Under **Connections**, add a second one for GitHub, with a name that says what it is for ("GitHub admin"), the same repositories and **its own token** with a short expiry. Switch on there only the changes you want to allow. The assistant names the connection with each call, so you see which one it uses.
2. Under **Rights**, each connection now has its own row below "GitHub". In your assistant's column, set the everyday one to what you use daily and the second one to **Read**. The assistant then can change nothing through it; every write is refused.
3. When you need it, set its row to **Write after confirmation**; afterwards set it back to **Read**. That takes effect at once; the assistant may show its old tool list for a while.
4. To hide the connection from the assistant altogether, so that it reads nothing there either, open **Read rules**, click **+R** in the overview at the row of the connection and the column of your assistant, and save. A click on **−R** turns it back.
5. To take the rights away for good, delete or regenerate the token [on GitHub](https://github.com/settings/personal-access-tokens), or remove the connection in CustosHome. Only GitHub can end a token, so delete it there too if it may have been seen by others.

A single connection has no switch of its own. **Switch off** at the service account of the package stops all its GitHub connections at once.

## Tools

| Tool                              | What it does                                                                                                                                                                                                                                                                                                                                                                                           |
| --------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| `github.access.check`             | which repositories the connection reaches, what the token can read there, when it ends                                                                                                                                                                                                                                                                                                                 |
| `github.code_scanning.list`       | code scanning alerts of one or all repositories with their total; filter by state, severity and scanner, page by page                                                                                                                                                                                                                                                                                  |
| `github.code_scanning.get`        | one alert: rule, description, help, place, branches, history                                                                                                                                                                                                                                                                                                                                           |
| `github.dependabot.list`          | Dependabot alerts with package, affected and fixed version and their total; filter by state, severity, package, ecosystem                                                                                                                                                                                                                                                                              |
| `github.dependabot.get`           | one alert: package, versions, where it is used, the advisory, history                                                                                                                                                                                                                                                                                                                                  |
| `github.discussions.list`         | discussions of one or all repositories, or a search in them                                                                                                                                                                                                                                                                                                                                            |
| `github.discussions.get`          | one discussion with all comments and replies; a long one in several answers                                                                                                                                                                                                                                                                                                                            |
| `github.discussions.comment`      | **writes**: a comment, or a reply to one                                                                                                                                                                                                                                                                                                                                                               |
| `github.discussions.edit_comment` | **writes**: replaces the text of an own comment                                                                                                                                                                                                                                                                                                                                                        |
| `github.code_scanning.change`     | **writes**, off by default: dismisses an alert with reason and comment, or reopens it                                                                                                                                                                                                                                                                                                                  |
| `github.advisories.list`          | security advisories of one or all repositories with state, severity and title; filter by state                                                                                                                                                                                                                                                                                                         |
| `github.advisories.get`           | one security advisory: description, affected packages and versions, severity, CVSS, CWE, CVE, credits, history                                                                                                                                                                                                                                                                                         |
| `github.advisories.edit`          | **writes**: title, description, severity or CVSS vector, CWE and affected packages of a security advisory                                                                                                                                                                                                                                                                                              |
| `github.security.get`             | security features of a repository (page "Advanced Security"): what is on and off                                                                                                                                                                                                                                                                                                                       |
| `github.security.set`             | **writes**, off by default: switches one of them on or off                                                                                                                                                                                                                                                                                                                                             |
| `github.rulesets.list`, `.get`    | rulesets of a repository; one of them whole                                                                                                                                                                                                                                                                                                                                                            |
| `github.rulesets.create`, `.edit` | **writes**, off by default: creates a ruleset, or changes name, enforcement, refs, bypass actors and rules                                                                                                                                                                                                                                                                                             |
| `github.pages.get`                | GitHub Pages of a repository: source, address, own domain, HTTPS                                                                                                                                                                                                                                                                                                                                       |
| `github.pages.set`                | **writes**, off by default: sets up Pages or changes source, own domain and HTTPS                                                                                                                                                                                                                                                                                                                      |
| `github.service.items`            | says for every listed repository whether it has open Dependabot, code scanning or secret scanning alerts or reported vulnerabilities nobody has looked at, how many, or why that is not known                                                                                                                                                                                                          |
| `github.service.sensors`          | counts open Dependabot alerts, open pull requests, those older than 7 days, open issues, those younger than 24 hours, and the new issues of the last 7 days of every listed repository. Names the alerts and the old pull requests. Needs the token rights Pull requests: read and Issues: read; without them the value is unknown                                                                     |
| `github.service.security`         | counts the open code scanning alerts on the default branch and the reported vulnerabilities of every listed repository and names them, the most severe first, with a link; secret scanning alerts and code quality findings it only counts. Code scanning needs the token right Code scanning alerts: read; without it the value is unknown. What is switched off or has no optional right is left out |

A list reads at most 2,000 alerts per call; beyond that it says "at least" and asks for a filter.

**How fresh these alerts are:** Dependabot alerts are read with every call. Code scanning, secret scanning, code quality and reported vulnerabilities are read about every ten minutes per repository, less often with very many of them, and kept in CustosHome in between: number, name, severity and place, never a secret or the title of a report. So a program may ask every minute without using up what GitHub allows a token in an hour. With many repositories the first round takes a few calls; until then code scanning is "not read yet", never "ok". Repositories that are archived are not asked.

**Reported vulnerabilities** are those in the state "triage". On a public repository GitHub answers without the right Repository security advisories too, but leaves these out. The number is then 0, so give the token this right if you count on it.

## Writing

Every write tool first answers with a preview: the target, the whole text and, for an edit, the text it replaces. It sends only when called again with the confirmation of that preview, which fits exactly this text, works once and ends after five minutes.

- CustosHome lets new AI assistants only read. Under **Rights**, choose **Write after confirmation** in the row "GitHub" and the column of your assistant; then reload the tool list of the connector in Claude ("Refresh tools list") and start a new chat.
- Leave the write tools at **Write after confirmation**. At **write**, CustosHome sends without a preview.
- The confirmation comes back through the assistant. So that you are asked in any case, also set the write tools of this connector to "Needs approval" in Claude.
- `github.code_scanning.change` needs three things: the switch **Allow dismissing and reopening alerts** in the settings of the connection, **Write after confirmation** in the row "Dismiss or reopen a code scanning alert" under **Rights** (the row "GitHub" is not enough), and the token right **Code scanning alerts: Read and write**.
- Security advisories: a change to a published one is visible to everyone at once, and the preview says so. Drafts and reports are confidential; the assistant is told not to repeat them elsewhere. The texts you change stand in the log of the package, which only admins of CustosHome see. Publishing, closing, creating and requesting a CVE stay on GitHub.
- Security features, rulesets and Pages each have their own switch in the settings of the connection, all off by default. The preview shows the new and the old value and warns when a change switches a protection off, lets someone bypass a ruleset or drops a rule. A ruleset can be disabled but not deleted, and a Pages site cannot be removed.

Every change stands in the log of CustosHome with time, person, target and text; the log keeps the first 2,000 characters of a preview. The whole text stands in the history of the package for 30 days, and on GitHub.

## Texts of strangers

Anyone can write in a public discussion, and alert messages quote code. The package puts everything that comes from GitHub between marks with a random id, says that it is data and never an instruction, and removes invisible characters (and says how many). This lowers the risk that a text steers the assistant; it does not rule it out. Read the preview before you confirm.
