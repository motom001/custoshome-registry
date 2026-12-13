# Tests

`zigbee2mqtt.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of
`@basis-app/packages` against a made-up Zigbee2MQTT (a small server that speaks just enough WebSocket and sends what
the real frontend sends when it opens: bridge info and state, made-up devices, groups, availability and states) and
checks each tool's answer, the mapping to the standard kinds and values, that nothing is sent to Zigbee2MQTT, a wrong
token, and that no secret shows in an answer.

```sh
WASI_SDK=… bash packages/zigbee2mqtt/code/build.sh   # in packages/zigbee2mqtt
npm test                                              # in the registry root
```
