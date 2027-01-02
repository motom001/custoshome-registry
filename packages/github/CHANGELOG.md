# Changelog

## 0.10.0

- The repositories to choose from stand in a table with owner and visibility, to sort and filter. "All repositories of the token" is a switch above it. What you chose stays as it is. An older CustosHome shows the plain list as before.

## 0.9.0

- **All repositories of the token:** "Allowed repositories" may stay empty. Then every repository GitHub names for the token counts, new ones too. A connection with names keeps exactly those until you change it.
- **Choose from a list** under "Allowed repositories": the package asks GitHub which repositories there are for the token and shows them to tick, private and archived ones marked. Typing by hand stays possible. It needs a CustosHome that offers the list; an older one shows the text field as before.
- For this the package also reaches `https://api.github.com/user/repos`, so CustosHome asks for your consent when you update.

## 0.8.0

- `service.items` and `service.security` also report secret scanning alerts and reported vulnerabilities nobody has looked at yet, and `service.security` counts the code quality findings. Secret scanning and code quality need the new, optional token rights Secret scanning alerts: read and Code quality: read; without them nothing changes.
- The package now asks for secret scanning alerts, always without the secrets themselves. It passes on only how many there are. Of a reported vulnerability it passes on only id, severity and link, not the title.
- **Test connection** says whether the two optional rights are there.

## 0.7.0

- `service.items` also reports open code scanning alerts (CodeQL, Trivy …): a repository with open ones is no longer "ok", and the answer says how many there are and how many of them are critical or high. A missing token right or an answer still to come is said as such.
- New tool `service.security`: counts the open code scanning alerts of every listed repository and names them, the most severe first, each with severity, place and a link to its page. It needs the token right Code scanning alerts: read.
- CustosHome reads these alerts about every ten minutes, so that a program may ask every minute without using up the hourly limit of the token.

## 0.6.0

- `service.sensors` names the entries behind its numbers (`affected`): the open Dependabot alerts with package and severity, and the open pull requests older than 7 days with title and age in days, each with a link to its page. At most 100 per number, fewer with many repositories; the number stays whole.

## 0.5.0

- `service.sensors` also counts, per repository, the open pull requests older than 7 days (normal: none) and the open issues younger than 24 hours.
- New issues in 7 days are counted in full. Until now the number stopped at 100. Where a count cannot be finished, the value is unknown instead of too small.
- With more than about forty repositories in one connection, the names of the numbers leave out the repository, so that all of them fit into one answer.

## 0.4.0

- New tools `service.items` and `service.sensors`: open Dependabot alerts, open pull requests, open issues and new issues of every listed repository, and what helps (`contents/service.yaml`), for programs that watch a home. They need the CustosHome image of the same day or newer.
- `service.sensors` counts pull requests and issues only when the token also has the rights Pull requests: read and Issues: read.

## 0.3.1

- Each tool that changes something says which rights it needs, so you can allow them one by one under Rights: commenting and creating a ruleset need Create, editing and switching Update, GitHub Pages both. If an AI assistant may already change something here, you accept this once in the row of the tool.

## 0.3.0

- Repository settings: see and change the security features (Dependabot, private vulnerability reporting, secret scanning with push protection, code scanning default setup), rulesets and GitHub Pages of a repository. Each of the three has its own switch in the settings of the connection, off by default, and every change shows the new and the old value first.
- Changing them needs the token right "Administration: Read and write"; the guide says how to keep it in a second connection.

## 0.2.0

- Repository security advisories: list and read them, and change title, description, severity or CVSS vector, weaknesses and affected packages after a preview with old and new and your confirmation. What is not published is marked as confidential. The token needs the right "Repository security advisories: Read and write".
- The guide recommends a second connection with its own token for far-reaching rights, and says how to close and open it.
- When GitHub does not accept a value, the answer names what it says about it.

## 0.1.3

- Dismissing and reopening code scanning alerts can be allowed now: the tool is locked for AI assistants until its own row under Rights is set. Before, someone who is the only admin could not allow it.

## 0.1.2

- The connection test names the one reason why something cannot be read: switched off in the repository, no results yet, or a missing right. Without an end date it says that the token most likely does not expire, and where to look.
- The guide says how to allow writing: new AI assistants only read at first.

## 0.1.1

- The field "Allowed repositories" shows a whole example and says that the address of a repository works too.
- The guide says when "Test connection" appears: after the first save.

## 0.1.0

- First version: reads code scanning alerts, Dependabot alerts and discussions of the repositories listed in the settings; comments, replies and edits own comments in discussions after a preview and confirmation; dismisses and reopens code scanning alerts when switched on. Several connections, each with its own fine-grained token and its own list, and a warning before a token ends.
