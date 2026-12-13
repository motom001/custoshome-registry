# Tests

`ablago.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of `@basis-app/packages`
against a made-up Ablago (a small HTTP server with the paths and answers of Ablago's API `/api/v1`, after its OpenAPI
description: folder types, folders, tasks, the full text of documents) and checks each tool's answer, that only GET
reaches Ablago, that a password field never shows, that `?passwoerter=anzeigen` is never asked for, that a bad id
never reaches a path and that the API key never shows in an answer.

```sh
WASI_SDK=… bash packages/ablago/code/build.sh   # in packages/ablago
npm test                                         # in the registry root
```
