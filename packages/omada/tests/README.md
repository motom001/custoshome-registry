# Tests

`omada.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of `@basis-app/packages`
against a made-up Omada controller (a small HTTP server with the paths of the Open API, a made-up site, devices and
clients) and checks the sign-in with client credentials, that the token is kept and renewed, each tool's answer, the
search in a made-up description of the Open API, that a change tool only reads in its preview and sends each change
once after the confirmation, that secrets of the network are hidden, and that the client secret never shows in an answer.

```sh
WASI_SDK=… bash packages/omada/code/build.sh   # in packages/omada
npm test                                        # in the registry root
```
