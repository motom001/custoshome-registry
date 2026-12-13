# Tests

`homey.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of `@basis-app/packages`
against a made-up Homey (a small HTTP server with the paths of Homey's local Web API, made-up rooms, devices, flows,
moods and history) and checks each tool's answer, the mapping to the standard kinds and values, that only GET reaches
Homey, that a bad value never reaches a path and that the API key never shows in an answer.

```sh
WASI_SDK=… bash packages/homey/code/build.sh   # in packages/homey
npm test                                        # in the registry root
```
