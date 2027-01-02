# Tests

`domusvigil.test.ts` reads the manifest and `contents/upstream.yaml` and checks which tools of DomusVigil's MCP server
count as reading, and that the package adds nothing to the questions DomusVigil itself asks CustosHome. The
pass-through itself (connect, token, tool list, calls) is tested in CustosHome (`gateway/src/upstream.test.ts`)
against a made-up server.

```sh
npm test   # in the registry root
```
