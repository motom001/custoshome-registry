# Tests

`jellyfin.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of `@basis-app/packages`
against a made-up Jellyfin (a small HTTP server with the paths of Jellyfin's REST API, made-up libraries, films,
series, sessions and tasks) and checks each tool's answer, that only GET reaches Jellyfin, that the key goes in the
`Authorization` header, that a value from the assistant is encoded before it reaches a query and that the API key
never shows in an answer.

```sh
WASI_SDK=… bash packages/jellyfin/code/build.sh   # in packages/jellyfin
npm test                                           # in the registry root
```
