# Tests

`actual_budget.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of
`@basis-app/packages` against a made-up Actual server (`server.ts`: the paths of the real one, a budget written with
SQLite, the sync with Actual's own library `@actual-app/crdt`) and checks what each tool answers and exactly which
changes it sends, that a preview sends nothing, and that key, passwords and token never show in an answer.

Before 0.1.0 the package was also compared with the official `@actual-app/api` 26.12 on a real sync server: balances
and every category of every month of an envelope, a tracking and an encrypted budget, before and after changes.

The days on which schedules repeat were compared the same way for 0.2.0: 600 random rhythms, next and last date.

```sh
npm run build:code   # in the registry root
npm test
```
