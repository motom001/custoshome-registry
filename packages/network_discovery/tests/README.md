# Tests

`network_discovery.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of `@basis-app/packages`. The package sends nothing; it asks CustosHome through `api`, so a made-up API stands in for the gateway and answers with made-up services and devices. The test checks what the package asks, how it lists services and devices, that the findings have the shape of the page "Found" (and match the signs of the packages that ship them), and how it explains an empty network, a missing right and a CustosHome without the network search. mDNS and SSDP themselves are tested in CustosHome (`gateway/src/network`).

```sh
WASI_SDK=… bash code/build.sh   # in packages/network_discovery
npm test                        # in the registry root
```
