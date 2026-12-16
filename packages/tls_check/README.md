# Certificate check

Lets your assistant read the TLS certificates of the services in your home network (the NAS, the router, the reverse proxy, the mail server …) and say whether they are trusted, fit the name and how long they last, so that no certificate ends unnoticed. It changes nothing: every tool only reads.

The package opens no connection itself. It asks **CustosHome**, which reads the certificate over HTTPS, plain TLS or STARTTLS (SMTP, submission, IMAP, POP3, FTP, LDAP) and sends nothing else. CustosHome reaches only hosts in private address ranges (the networks it is in, or the ranges you set) and the hosts you name in the settings, at most 30 checks a minute, and logs every check. The package needs the right `network.tls`, which you confirm when installing it. It needs CustosHome with the network checks (from December 2026).

## Setting up

| Setting                  | What                                                                                                                                                                                                                                                           |
| ------------------------ | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Hosts                    | the services to check together, one per line, e.g. `nas.home.example:5001` or `smtp://mail.home.example:587`; behind a reverse proxy `app.home.example@192.168.1.2` (connect to the address, send the name as SNI); `*.home.example` names every host below it |
| Allowed ranges           | private ranges whose services may be checked; empty: the networks CustosHome is in                                                                                                                                                                             |
| Warn days before the end | a certificate ending within so many days needs attention (21)                                                                                                                                                                                                  |

## Tools

| Tool                           | What it answers                                                                                                                  |
| ------------------------------ | -------------------------------------------------------------------------------------------------------------------------------- |
| `tls_check.certificate.check`  | one service: trusted or why not (self-signed, own CA, chain incomplete), name fits, days left, names, TLS version, cipher, chain |
| `tls_check.certificates.check` | up to ten services at once, the hosts of the settings unless named, sorted into problem, attention and fine                      |
