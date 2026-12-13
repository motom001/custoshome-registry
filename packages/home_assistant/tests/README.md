# Tests

`home_assistant.test.ts` reads the manifest and `contents/upstream.yaml` and checks which tools of Home Assistant's
MCP server count as reading: the names below are the ones the server offers in its two tool sets. A tool that is
not clearly reading must stay a write, so it asks for confirmation in CustosHome. The pass-through itself (connect,
token, tool list, calls) is tested in CustosHome (`gateway/src/upstream.test.ts`) against a made-up server.

`standard-tools.test.ts` runs the module from `code/build.sh` in the runner of `@basis-app/packages` against a made-up
Home Assistant (a small HTTP server with `/api/states`, `/api/template`, `/api/history` and `/api/config`, made-up
areas and entities) and checks each standard tool's answer, the kinds and values after Matter, that only the template
is a POST, and that the token never shows in an answer.

```sh
WASI_SDK=… bash packages/home_assistant/code/build.sh   # in packages/home_assistant
npm test                                                 # in the registry root
```
