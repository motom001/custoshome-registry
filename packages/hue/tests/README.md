# Tests

`hue.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of `@basis-app/packages`
against a made-up Hue Bridge (a small HTTPS server with a self-signed certificate made for the test, the path
`/clip/v2/resource` of the CLIP API v2, made-up rooms, zones, lights, sensors, scenes and automations) and checks each
tool's answer, the mapping to the standard kinds and values, that only GET reaches the bridge, that the application key
never shows in an answer, and that a certificate not trusted, or not the pinned one, stops every call.

```sh
WASI_SDK=… bash packages/hue/code/build.sh   # in packages/hue
npm test                                      # in the registry root
```
