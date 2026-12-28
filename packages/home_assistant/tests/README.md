# Tests

`home_assistant.test.ts` reads the manifest: code only, the address and a sealed token, 18 tools.

`standard-tools.test.ts` runs the module from `code/build.sh` in the runner of `@basis-app/packages` against a made-up
Home Assistant (a small HTTP server with `/api/states`, `/api/template`, `/api/history` and `/api/config`, made-up
areas and entities) and checks each standard tool's answer, the kinds and values after Matter, that only the template
is a POST, and that the token never shows in an answer.

`full.test.ts` runs the same module against a made-up Home Assistant that also speaks its WebSocket API by hand
(the auth step, results by id) and checks the registries, integrations, repairs, logs, energy, add-ons,
automations with traces, states, history, statistics, logbook, templates and actions; that a preview changes
nothing and shows before and after; that many entries go in one call, nothing twice and one failure not stopping the
others; setup flows, dashboards and several automations at once; that a confirmed change sends exactly the right command; that a secret the
assistant saw as (hidden) is put back when an automation is saved; and that tokens, webhook ids and picture tokens
never show in an answer.

```sh
WASI_SDK=… bash packages/home_assistant/code/build.sh   # in packages/home_assistant
npm test                                                 # in the registry root
```
