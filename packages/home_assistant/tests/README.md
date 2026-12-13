# Tests

`home_assistant.test.ts` reads the manifest and `contents/upstream.yaml` and checks which tools of Home Assistant's
MCP server count as reading: the names below are the ones the server offers in its two tool sets. A tool that is
not clearly reading must stay a write, so it asks for confirmation in CustosHome. The pass-through itself (connect,
token, tool list, calls) is tested in CustosHome (`gateway/src/upstream.test.ts`) against a made-up server.

```sh
npm test   # in the registry root
```
