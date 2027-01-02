# netcup CCP (panel)

Lets your assistant read what your own [netcup-ccp](https://github.com/motom001/netcup-ccp) panel knows about your netcup customer accounts: which domains you have, which DNS records a zone holds, whether a DNS change has already arrived worldwide, whether the mail settings of a domain are sound, which servers run, and whether your websites and their certificates are fine. It changes nothing: every tool only reads.

The package talks only to **your netcup-ccp container in the home network**, with its read token. It never talks to netcup itself: netcup's API keys and the SCP sign-in stay in the panel, and the panel keeps netcup's request limit.

Without the panel, or to change a DNS record, take [netcup](../netcup): it talks to netcup directly.

## Setting up

1. Give netcup-ccp a read token: set `READ_TOKEN` (or `READ_TOKEN_FILE`) to at least 24 random characters, for example from `openssl rand -hex 32`, and restart the container. The token may only read accounts, domains, zones, servers, websites and the container's state; Plesk logins, the SCP sign-in and every change stay with the panel's own sign-in.

   In a `docker-compose.yml`:

   ```yaml
   services:
     netcup-ccp:
       environment:
         READ_TOKEN: "<the token>"
   ```

   then `docker compose up -d netcup-ccp`.

2. In CustosHome, open the package and set:

| Setting              | What                                                                                         |
| -------------------- | -------------------------------------------------------------------------------------------- |
| Address of the panel | the address of the netcup-ccp container in the home network, e.g. `http://192.168.1.20:8080` |
| Read token           | the `READ_TOKEN` from step 1; CustosHome keeps it sealed, the assistant never sees it        |

## Tools

| Tool                       | What it answers                                                                                                 |
| -------------------------- | --------------------------------------------------------------------------------------------------------------- |
| `netcup_ccp.accounts.list` | customer accounts with id, customer number, which netcup APIs they use, whether their servers are connected     |
| `netcup_ccp.domains.list`  | the domains of every account, or of one (`account`)                                                             |
| `netcup_ccp.dns.records`   | the zone of a domain (TTL, serial, DNSSEC, which API) and its records; filter by `type` or `host`               |
| `netcup_ccp.dns.status`    | how far each record set has got: queued, saved at netcup, on netcup's name servers, seen worldwide              |
| `netcup_ccp.mail.check`    | MX, SPF, DKIM, DMARC and DNSSEC of a domain, each with a verdict and the values found                           |
| `netcup_ccp.servers.list`  | servers from netcup's Server Control Panel: state, uptime, IP addresses, cores, memory, disk; filter by `query` |
| `netcup_ccp.sites.list`    | watched websites: status code, response time, how long the certificate is valid                                 |
| `netcup_ccp.system.info`   | version of netcup-ccp, its accounts, whether its sign-in is on and whether it keeps its data                    |

The account is found by the domain unless one is named. Changing DNS records or starting and stopping servers may follow as a second step, each with a preview and a confirmation.
