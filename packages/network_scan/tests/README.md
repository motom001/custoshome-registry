# Tests

`network_scan.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of `@basis-app/packages`. The package sends nothing; it asks CustosHome through `api`, so a made-up API stands in for the gateway and answers with made-up hosts, ports and pages. The test checks what the package asks, how it says hosts, ports and pages, that it knocks on the allowed ranges when no targets are named, and how it explains targets outside the fence, a missing right and a CustosHome without the network scan. Knocking and reading pages themselves are tested in CustosHome (`gateway/src/network`).

```sh
WASI_SDK=… bash code/build.sh   # in packages/network_scan
npm test                        # in the registry root
```
