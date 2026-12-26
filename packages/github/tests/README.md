# Tests

`github.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of `@basis-app/packages`
against a made-up GitHub (a fetch that answers like `api.github.com`, with made-up repositories, alerts and discussions)
and checks each tool's answer, that a repository outside the list is refused before anything is asked, that long
discussions come whole over several answers, that texts from GitHub stay between their marks, that a preview sends
nothing and a confirmed call exactly the shown text, that only own comments can be edited, that
repository settings change only where the connection allows it and with exactly one request, and that the token never
shows in an answer or a log.

```sh
WASI_SDK=… bash packages/github/code/build.sh   # in packages/github
npm test                                         # in the registry root
```
