# Tests

`mqtt.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of `@basis-app/packages`
over a real TCP connection to a made-up broker (`broker.ts`), which speaks as much of MQTT 5 and 3.1.1 as the package
uses. It checks which topics are allowed and refused, what becomes of each message, also when the connection breaks, and
that no password shows in an answer or a log.

Before 0.1.0 every tool also ran against Mosquitto 2.0.18, over plain TCP and over TLS with a pinned certificate, with a
user whose topics the broker limits. It has not run against EMQX.

```sh
npm run build:code   # in the registry root
npm test
```
