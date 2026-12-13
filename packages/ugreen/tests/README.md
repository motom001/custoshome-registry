# Tests

`ugreen.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of `@basis-app/packages`
against a made-up UGOS (a small HTTP server with the paths of its web API and a made-up NAS). The made-up NAS hands out
a fresh RSA key in `x-rsa-token` and decrypts the password the package sends, so the test checks the whole sign-in:
the key in the header, PKCS #1 v1.5 encryption, the kept token and a new sign-in when the NAS no longer accepts it. It
also checks each tool's answer and that the password never shows, neither in an answer nor in a URL.

```sh
WASI_SDK=… bash packages/ugreen/code/build.sh   # in packages/ugreen
npm test                                         # in the registry root
```
