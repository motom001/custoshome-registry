# netcup

Connects your customer account at [netcup](https://www.netcup.com). For now it covers **DNS**: it lists your domains and records and points a single record to a new address, for example when your internet connection gets another one. A script in Home Assistant can do that by itself, like DynDNS, and reaches only the records you name.

The package talks to netcup directly with the keys of your account; no other program is needed. [netcup CCP (panel)](../netcup_ccp) is for those who run the netcup-ccp panel: it reads domains, servers, websites and mail settings from there and changes nothing.

## Two systems at netcup

netcup is moving its customers' domains to **CloudDNS**, step by step and by itself. Each system has its own API:

| The domain is on                                                             | In the CCP it has the tab | API                                   |
| ---------------------------------------------------------------------------- | ------------------------- | ------------------------------------- |
| CloudDNS                                                                     | CloudDNS                  | REST API, with an **API key**         |
| the older name servers (`root-dns`, `second-dns` and `third-dns.netcup.net`) | DNS                       | legacy API, with a **legacy API key** |

With every call the package asks netcup where the domain is and takes the right way. When netcup moves your domain, nothing has to be changed in your script. netcup says that the legacy API will end, but names no date; once all your domains have moved, you can empty the three legacy fields.

## Setting up

1. In the CCP of netcup, under **Master data → API**, make an **API key**. It is needed in any case: it lists your domains.
2. If a domain is not on CloudDNS yet, make a **legacy API key** and an **API password** there too.
3. Create the record once in the CCP, for example `home` of the type A. The package changes records, it never creates or deletes any.
4. Enter the keys in the settings of the package and save. Then choose the records under **Records that may be changed**: **Choose from a list** shows them as a table to sort and filter, and the switch above it allows all, also future ones.

| Setting                     | What                                                                                                              |
| --------------------------- | ----------------------------------------------------------------------------------------------------------------- |
| API key                     | the key of the REST API from step 1                                                                               |
| Customer number             | only for the legacy API                                                                                           |
| Legacy API key              | only for the legacy API                                                                                           |
| Legacy API password         | only for the legacy API; not the password of the CCP                                                              |
| Records that may be changed | one per line, such as `A home.example.org`. Empty: nothing can be changed, by anybody. `*`: all, also future ones |

CustosHome keeps the keys sealed; neither the assistant nor your script sees them. At netcup a key reaches the whole customer account; the list of records is what keeps it to one. With all records allowed, the rights in CustosHome alone say who may change them.

## Tools

| Tool                  | Kind   | What it answers or does                                                                                                                                  |
| --------------------- | ------ | -------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `netcup.domains.list` | read   | the domains and whether each is on CloudDNS                                                                                                              |
| `netcup.dns.list`     | read   | the records of a `domain` with type, full name, value and TTL, and which may be changed; filter by `type` or `query`                                     |
| `netcup.dns.set`      | change | gives the record `name` of the `type` (A unless given) a new `value`; on CloudDNS also a new `ttl`. If the value is there already, netcup gets no change |

`dns.set` changes nothing and says why when the record is not in the settings, does not exist, exists more than once, or when the value does not fit, such as the `0.0.0.0` of a router without a connection.

## A script in Home Assistant

1. In CustosHome, under **My account**, make an API key that may change things. Under **Rights**, in the column of this key, allow reading `fritzbox.overview` and changing with `netcup.dns.set` **without asking**, and switch everything else off.
2. In `secrets.yaml` of Home Assistant: `custoshome_key: "Bearer bas_key_…"`.
3. In `configuration.yaml`, with your own address, record and connections:

```yaml
rest_command:
  custoshome_internet:
    url: http://192.168.1.10:8080/rest/v1/fritzbox/@default/overview
    headers: { Authorization: !secret custoshome_key }
    timeout: 60
  custoshome_dns:
    url: http://192.168.1.10:8080/rest/v1/netcup/@netcup/dns/set
    method: post
    headers: { Authorization: !secret custoshome_key }
    content_type: application/json
    payload: '{"name": "home.example.org", "type": "A", "value": "{{ ip }}"}'
    timeout: 60

automation:
  - alias: Keep the DNS record up to date
    mode: single
    triggers:
      - trigger: time_pattern
        minutes: "/5"
    actions:
      - action: rest_command.custoshome_internet
        response_variable: box
      - variables:
          ip: "{{ ((box.content.data | default({}, true)).internet | default({}, true)).ipv4 | default('', true) if box.status == 200 and box.content is mapping else '' }}"
      - condition: template
        value_template: "{{ ip != '' }}"
      - action: rest_command.custoshome_dns
        data: { ip: "{{ ip }}" }
        response_variable: dns
      - if: "{{ dns.status != 200 or dns.content.failed | default(false) }}"
        then:
          - action: persistent_notification.create
            data:
              title: DNS record not changed
              message: "{{ dns.content.text | default(dns.content) }}"
```

The part after `@` is the short name of the connection. `/rest/v1/openapi.json` shows the exact addresses your key may use.

The call may run every few minutes: as long as the address is the same, netcup gets no change. Each call takes a few of the 180 requests per minute netcup allows for a customer account.

## Good to know

- **How long others see the old address** depends on the TTL. On CloudDNS each record has its own; 300 seconds suit an address that changes. On the older name servers there is one for the whole zone, and only the CCP changes it.
- **IPv6:** the address in `fritzbox.overview` is the one of the FRITZ!Box itself. It does not lead to a server behind it, which has an address of its own.
- **TXT, MX and other types** are listed, but not changed.
