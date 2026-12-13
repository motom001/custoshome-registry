# Tests

`docker.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of `@basis-app/packages`
against a made-up socket proxy (a small HTTP server with made-up containers) and checks each tool's answer, that
environment variables never show, that a bad container name never reaches the proxy, and the framed log stream.

```sh
WASI_SDK=… bash packages/docker/code/build.sh   # in packages/docker
npm test                                         # in the registry root
```
