# Tests

`npm.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of `@basis-app/packages`
against a made-up Nginx Proxy Manager (a small HTTP server with the paths of its API, made-up hosts, certificates in
the old and the new date format, streams and access lists) and checks each tool's answer, that only the sign-in is
not a GET, and that the password, the token, user names of access lists and custom Nginx configuration never show in
an answer.

```sh
WASI_SDK=… bash packages/npm/code/build.sh   # in packages/npm
npm test                                      # in the registry root
```
