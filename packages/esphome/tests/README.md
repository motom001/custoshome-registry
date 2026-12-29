# Tests

`esphome.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of `@basis-app/packages`
against a made-up Device Builder (`server.ts`: the WebSocket and the MCP endpoint with answers shaped like the real
ones) and checks what each tool answers and sends, that a preview changes nothing, and that no password or key shows in
an answer, in whatever form it stands in the YAML.

Before 0.1.0 the package also ran against a real ESPHome Device Builder 1.30.2 with ESPHome 2026.12.2 and made-up
devices, one of them a real program built for the platform `host`: reading, live logs, every change of a configuration,
building, and signing in and out. Installing over the air was tried only against the made-up one.

```sh
npm run build:code   # in the registry root
npm test
```
