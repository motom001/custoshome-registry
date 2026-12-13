# Tests

`reolink.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of `@basis-app/packages`
against a made-up Reolink device (a small HTTP server that answers `POST /cgi-bin/api.cgi` like a camera or an NVR:
token login, one JSON array of commands per request, made-up channels, detections, recordings and streams). It checks
each tool's answer, the triggers read from the recordings' file names, that every call signs out again, that only
Login, Logout, Search and Get commands reach the device, and that neither the password nor the token shows in an answer.

```sh
WASI_SDK=… bash packages/reolink/code/build.sh   # in packages/reolink
npm test                                          # in the registry root
```
