# Changelog

## 0.2.0

- The package is called `netcup` (before: `netcup_dns`), and DNS is a group of its tools: `dns.list` and `dns.set` instead of `records.list` and `records.set`. The update takes its place; enter the keys and the records that may be changed once more, allow the tools under Rights again, and change the address in your script.

## 0.1.0

- First version: lists the domains and DNS records of a netcup customer account and gives a single existing A, AAAA or CNAME record a new value, only where the settings allow it. Uses the REST API for domains on CloudDNS and the legacy API for the others, chosen anew with every call.
