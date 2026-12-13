# Tests

`adguard_home.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of
`@basis-app/packages` against a made-up AdGuard Home (a small HTTP server with the paths of its `/control/` API,
made-up lists, clients, statistics and queries) and checks each tool's answer, that only GET reaches AdGuard Home,
that a search is percent-encoded before it goes into a URL and that the password never shows in an answer.

```sh
WASI_SDK=… bash packages/adguard_home/code/build.sh   # in packages/adguard_home
npm test                                               # in the registry root
```
