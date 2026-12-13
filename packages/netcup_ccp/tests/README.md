# Tests

`netcup_ccp.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of `@basis-app/packages`
against a made-up netcup-ccp panel (a small HTTP server with the paths and answers of the panel's API, made-up customer
accounts, `example.*` domains and documentation addresses) and checks each tool's answer, that only the paths the read
token may use are asked, all with GET, that a bad domain never reaches a path, and that the token never shows in an answer.

```sh
WASI_SDK=… bash code/build.sh   # in packages/netcup_ccp
npm test                         # in the registry root
```
