# DomusVigil

Lets your assistant ask [DomusVigil](https://github.com/motom001/domusvigil) through CustosHome how the home is doing: what is broken or noticeable, how each service is doing, which updates are there and what was wrong before. The rights matrix and the log of CustosHome apply. The package only reads.

## Set up

**You need a DomusVigil newer than 0.2.0.** Version 0.2.0 and older have no MCP server: you cannot create a key there, and **Test connection** fails.

1. Create a key in the Workbench of DomusVigil. It is shown only once and only reads. There is one key; a new one replaces the old one at once.
2. In CustosHome install this package, enter the address (for example `http://192.168.1.40:3000`, without `/mcp`) and paste the key. It is stored sealed and never shown again.
3. **Test connection** shows whether CustosHome reaches DomusVigil with the key.

## Tools

They are called `domusvigil.home.<tool>` and are open to a new connection.

| Tool               | Shows                                                                  | Input             |
| ------------------ | ---------------------------------------------------------------------- | ----------------- |
| `list_open_faults` | what is broken or noticeable now, broken first                         | `service`         |
| `list_services`    | the state of each service, with the number of its faults and updates   | none              |
| `list_updates`     | newer versions, with the version that runs                             | `service`         |
| `list_history`     | faults that are over, newest first, from the last 100 DomusVigil keeps | `service`, `days` |

`service` is the id of a service from `list_services`; it stays the same when the service gets another name.

The answers are JSON with German field names, for example `zustand`, `seit` and `grund`. Each says when DomusVigil last checked and whether that is out of date. `weitere` is the number of entries left out of a long answer.

Faults somebody knows about or has muted are only counted. Notes come along, names of people do not.

## No circle

DomusVigil gets its data from CustosHome, through `service.items.list` and `service.sensors.list`. This package adds nothing to either of them, otherwise DomusVigil would watch itself. Do not allow the key that DomusVigil uses in CustosHome to use this package.
