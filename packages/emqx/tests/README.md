# Tests

`emqx.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of `@basis-app/packages`
against a made-up EMQX (a small HTTP server with the paths and answers of the real one) and checks what each tool
answers and exactly which changes it sends, that a preview sends nothing, and that the key and secrets in messages
never show in an answer.

Before 0.1.0 every tool also ran against a real EMQX Enterprise 6.3.4 and an open source EMQX 5.8.9 in Docker, with an
MQTT client that sent and listened, and with keys of the roles Administrator and Viewer.

```sh
npm run build:code   # in the registry root
npm test
```
