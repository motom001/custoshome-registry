# Tests

`dns_check.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of `@basis-app/packages`. The package sends no DNS packet; it asks CustosHome through `api`, so a made-up API stands in for the gateway and answers with made-up records. The test checks what the package asks (path and body), how it says each answer, that it falls back to the servers of the settings, and how it explains a refused server, a missing right and a CustosHome without the network checks. The DNS codec itself is tested in CustosHome (`gateway/src/network`).

```sh
WASI_SDK=… bash code/build.sh   # in packages/dns_check
npm test                        # in the registry root
```
