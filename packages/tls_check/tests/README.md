# Tests

`tls_check.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of `@basis-app/packages`. The package opens no connection; it asks CustosHome through `api`, so a made-up API stands in for the gateway and answers with made-up certificates. The test checks what the package asks (path and body), how it says each answer, that it reads protocol and port from a host, checks the hosts of the settings together and sorts them, and how it explains a refused host, a missing right and a CustosHome without the network checks. The TLS and STARTTLS probe itself is tested in CustosHome (`gateway/src/network`).

```sh
WASI_SDK=… bash code/build.sh   # in packages/tls_check
npm test                        # in the registry root
```
