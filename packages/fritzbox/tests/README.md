# Tests

`fritzbox.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of `@basis-app/packages`
against a made-up FRITZ!Box (a small HTTP server with the device description of TR-064, SOAP actions behind HTTP digest
authentication, the list files for hosts, calls, messages and the mesh, made-up devices and numbers) and checks the
sign-in (also without a user name, and with a wrong password), what it says when the box cannot be reached (a
self-signed certificate made for the run and not trusted, a closed port), each tool's answer and area, the search in a made-up
description of a service, that a change tool only reads in its preview and sends each change once after the
confirmation, that a factory reset is refused, and that the password, Wi-Fi keys, the provider's sign-in and session
ids never show in an answer.

```sh
WASI_SDK=… bash packages/fritzbox/code/build.sh   # in packages/fritzbox
npm test                                           # in the registry root
```
