# File storage

Lets your assistant work with files on your NAS and servers: "Put this document into Invoices on the NAS", "What is in the folder Contracts?", "Get me the power bill of last year". Works over **SFTP, WebDAV, FTPS and FTP**, with one connection per server.

## Set up

1. On the server, best make a user of its own that may reach only the folder for the assistant.
2. In CustosHome install this package and add a connection. Choose the protocol and enter server, start folder, user and password (or, for SFTP, a private key).
3. **Test connection** shows whether CustosHome gets in and how many entries the start folder has.

| Protocol | Server, for example             | Good to know                                                                     |
| -------- | ------------------------------- | -------------------------------------------------------------------------------- |
| SFTP     | `192.168.1.20`                  | Recommended. CustosHome remembers the key of the server and refuses another one. |
| WebDAV   | `https://192.168.1.20:5006/dav` | Nextcloud: `https://cloud.home.example/remote.php/dav/files/<user>`              |
| FTPS     | `192.168.1.20`                  | FTP with TLS; "implicit" only for old servers on port 990.                       |
| FTP      | `192.168.1.20`                  | **Not encrypted:** password and files can be read along on the way.              |

If the server signed its certificate itself, the test names its fingerprint. Compare it with the server and enter it in the settings; from then on only this certificate counts.

## Tools

They appear as `file_storage.files.<tool>`, with rights per connection.

- **`list`, `read`, `download`** (reading): open to a new connection. `read` returns text files up to 1 MB. `download` gives the assistant an address of CustosHome, good for 10 minutes and for this one file; whoever has the address can get the file.
- **`store`** (create; to replace a file also change): asks you each time and shows name, size and place. An existing file is replaced only when the request says so.
- **`change`** (create folders, move, delete, each its own right): asks you first. A folder is deleted only when it is empty. There is no recycle bin.

A new connection does not see `store` and `change`; allow them under **Rights**. There you can also set reading to ask first.

## Limits

- Files up to 200 MB. Your reverse proxy must pass on `/upload/` and `/download/` and allow files of this size.
- The environment of the chat must be allowed to reach the address of CustosHome. If it is not, you drop a file to store into the request yourself, and open a download in the browser.
- The assistant reaches nothing outside the start folder. Over SFTP this holds for links on the server too; over FTP and WebDAV the server decides where its links lead.
- WebDAV signs in with user and password (Basic). Servers that ask only for Digest do not work.
