# Tests

`file_storage.test.ts` checks that the manifest brings the settings CustosHome reads by name, that SFTP is the default
and that plain FTP carries its warning in both languages. The protocols, the tools and the way of a file are tested in
CustosHome (`gateway/src/storage/storage.test.ts`, `gateway/src/gateway.test.ts`) against made-up servers.

```sh
npm test   # in the registry root
```
