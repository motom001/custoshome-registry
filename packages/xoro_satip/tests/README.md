# Tests

`xoro_satip.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of
`@basis-app/packages` against a made-up Xoro (a small HTTP server with the two CGI paths of the web interface and a
made-up status: name, firmware, eight tuners, two of them in use) and checks each tool's answer, the level and
quality computed as the web interface does, that the package logs in only when the status is refused, that it posts
nothing but `cmd=basic_info` and the login, and that the password never shows in an answer.

```sh
WASI_SDK=… bash packages/xoro_satip/code/build.sh   # in packages/xoro_satip
npm test                                             # in the registry root
```
