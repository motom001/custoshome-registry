# Tests

`netcup_dns.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of `@basis-app/packages`
against a made-up netcup (a fetch that answers like the REST API and the legacy API, with made-up keys, `example.*` domains
and documentation addresses). It checks what each tool answers, exactly which change goes out and through which API, that a
preview and a refusal send none, and that no key shows in an answer.

The answers follow the OpenAPI description of the REST API and what [netcup-ccp](https://github.com/motom001/netcup-ccp)
learned from both APIs. The package itself has not run against the real netcup.

```sh
npm run build:code   # in the registry root
npm test
```
