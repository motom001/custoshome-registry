# Tests

`tvheadend.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of `@basis-app/packages`
against a made-up TVHeadend (a small HTTP server with the paths of TVHeadend's HTTP API, made-up channels, guide,
recordings, tuners and streams) and checks each tool's answer, that only GET reaches TVHeadend, that a value from the
assistant is encoded before it reaches a query, that a user without admin rights still gets the overview and that
the password never shows in an answer.

```sh
WASI_SDK=… bash packages/tvheadend/code/build.sh   # in packages/tvheadend
npm test                                            # in the registry root
```
