# Tests

`adguard_home_sync.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of
`@basis-app/packages` against a made-up AdGuard Home Sync (a small HTTP server with the paths and the log format of the
real one) and checks each tool's answer, that a preview only reads, that a failed sync is reported as failed although
the server answers 200, that no login and no debug entry shows in an
answer, and that the state and the measured values fit `service` 1.

Before 0.1.0 every tool also ran against the real AdGuard Home Sync, 0.10.4 and the development version of
2026-12-29, between two real AdGuard Home 1.0.3 with made-up settings.

```sh
npm run build:code   # in the registry root
npm test
```
