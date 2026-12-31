# AdGuard Home

Lets your assistant read your AdGuard Home: whether protection is on, how many queries were blocked today, which device asks the most, why a site does not load and which rule of which list blocks it, which lists, own rules, clients and DNS rewrites there are. It changes nothing: every tool only reads, and the package only sends GET.

The package talks to AdGuard Home **in the home network**, through the HTTP API of its web interface (`/control/…`). Nothing goes through a cloud.

## Setting up

1. Pick a user of AdGuard Home for CustosHome. AdGuard Home knows no read-only users, so every user may change settings through the API; the package itself never does. If you want a user only for CustosHome, add it under `users` in `AdGuardHome.yaml` (password as a bcrypt hash) and restart AdGuard Home.
2. In CustosHome, open the package and set:

| Setting                 | What                                                                                            |
| ----------------------- | ----------------------------------------------------------------------------------------------- |
| Address of AdGuard Home | the address of its web interface with port, e.g. `http://192.168.1.2:3000` or `https://dns.lan` |
| User name               | the user from step 1; leave empty only if AdGuard Home has no users                             |
| Password                | the password of this user; CustosHome keeps it sealed, the assistant never sees it              |

With `https` and a self-signed certificate, check and trust its fingerprint in the Settings tab of the package.

## Tools

| Tool                              | What it answers                                                                                           |
| --------------------------------- | --------------------------------------------------------------------------------------------------------- |
| `adguard_home.system.info`        | version, protection on, off or paused, where DNS listens, since when it runs, lists and rules on          |
| `adguard_home.stats.get`          | queries and blocked queries, average answer time, most asked and blocked domains, most active clients     |
| `adguard_home.querylog.list`      | the newest queries with client, domain, what happened and the rule; filter by `search` and `status`       |
| `adguard_home.domains.check`      | whether a domain is blocked, allowed or rewritten, and by which rule of which list; optionally per client |
| `adguard_home.filters.list`       | blocklists and allowlists with rules and last update, own rules, blocked services                         |
| `adguard_home.clients.list`       | clients set up with addresses, tags and own settings; clients AdGuard Home only saw                       |
| `adguard_home.discovery.findings` | MAC and IP addresses of DHCP leases and clients set up, for the page "Found" of CustosHome                |
| `adguard_home.rewrites.list`      | DNS rewrites, domain and answer, on or off                                                                |
| `adguard_home.service.items`      | says whether AdGuard Home runs and protects, why not, and which version runs                              |
| `adguard_home.service.sensors`    | gives the number of DNS queries, the share of blocked ones and the average answer time as measured values |

Each tool answers with a short text and with structured data (`structuredContent` in MCP) that holds the same and more as fields: numbers, ISO 8601 times, durations in milliseconds (`_ms`), and for each query the client, the question, what AdGuard Home did (`action`: `answered`, `allowed`, `blocked`, `safe_search`, `rewritten`, `error`), the rules with their list, the answer and the upstream. A list that does not fit into one answer is cut by whole entries with `truncated` and `total`. Addresses of filter lists come without user, password and query, and own upstreams of a client only as a count, since they may carry a key.

Pausing protection, unblocking a domain or refreshing the lists follow later, each with a preview and a confirmation.
