# Files over WebDAV

Lets your assistant work with files on your NAS and servers over **WebDAV**: "Put this document into Invoices on the NAS", "What is in the folder Contracts?", "Get me the power bill of last year". One connection per server.

## Set up

1. Switch on WebDAV on the server, and best make a user of its own there that may reach only the folder for the assistant.
2. Install this package in CustosHome and add a connection with address, start folder, user and password.
3. **Test connection** shows whether CustosHome gets in and how many entries the start folder has.

A server that announces itself in the network appears on the page "Found" with its address filled in, when the package `network_discovery` is installed.

## Good to know

**Nextcloud:** the address is `https://cloud.home.example/remote.php/dav/files/<user>`. With a second factor make an app password in Nextcloud under Settings, Security.

If the server signed its certificate itself, the test names its fingerprint. Compare it with the server and enter it in the settings; from then on only this certificate counts.

## Tools

They appear as `webdav.files.<tool>`, with rights per connection.

- **`list`, `read`, `download`** (reading): open to a new connection. `read` returns text files up to 1 MB. `download` gives the assistant an address of CustosHome, good for 10 minutes and for this one file; whoever has the address can get the file.
- **`store`** (create; to replace a file also change): asks you each time and shows name, size and place. An existing file is replaced only when the request says so.
- **`change`** (create folders, move, delete, each its own right): asks you first. A folder is deleted only when it is empty. There is no recycle bin.
- **`edit`** (change, a right of its own): replaces exact places in a text file, for example a version in a compose file, for programs with an API key too. It shows you the changed lines and asks you each time. If the file changed since it was read, nothing happens. Whether owner and rights of the file stay is up to the server.

A new connection does not see `store`, `change` and `edit`; allow them under **Rights**. **Whoever may change compose files controls the whole server:** take a connection of its own for them, with only their folder as start folder, and leave `edit` at asking. There you can also set reading to ask first.

## Limits

- Files up to 200 MB. Your reverse proxy must pass on `/upload/` and `/download/` and allow files of this size.
- The environment of the chat must be allowed to reach the address of CustosHome. If it is not, you drop a file to store into the request yourself, and open a download in the browser.
- The assistant reaches nothing outside the start folder. Where links on the server lead is for the server to decide.
- It signs in with user and password (Basic). Servers that ask only for Digest do not work.
