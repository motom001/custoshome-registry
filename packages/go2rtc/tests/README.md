# Tests

`go2rtc.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of `@basis-app/packages`
against a made-up go2rtc (a small HTTP server with the paths and answers of the real one) and checks what each tool
answers and exactly which requests it sends, that a preview sends only GET, that sources which run commands, reach
files or carry a password are refused, that the sign-in of the cameras goes only to the home network, and that no
password, key or command ever shows in an answer.

Before 0.1.0 every tool was also run against a real go2rtc 1.11.0 with made-up streams.

```sh
npm run build:code   # in the registry root
npm test
```
