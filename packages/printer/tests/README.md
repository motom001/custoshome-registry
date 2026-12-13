# Tests

`printer.test.ts` builds nothing itself: it runs the module from `code/build.sh` in the runner of `@basis-app/packages`
against two made-up printers (a small HTTP server that reads and writes IPP, with made-up state, supplies and jobs) and
checks each tool's answer, that only Get-Printer-Attributes and Get-Jobs reach the printer, the sign-in, and that the
password never shows in an answer.

```sh
WASI_SDK=… bash packages/printer/code/build.sh   # in packages/printer
npm test                                          # in the registry root
```
