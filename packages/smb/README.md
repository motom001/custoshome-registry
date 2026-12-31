# Windows shares (SMB)

Lets your assistant work with files on your NAS and servers over **SMB**: "Put this document into Invoices on the NAS", "What is in the folder Contracts?", "Get me the power bill of last year". One connection per server.

## Set up

1. On the NAS or PC, best make a user of its own that may reach only the share for the assistant.
2. Install this package in CustosHome and add a connection with server, share, start folder, user and password. For `\\nas\Documents\Invoices` the share is `Documents` and the start folder `/Invoices`.
3. **Test connection** shows whether CustosHome gets in and how many entries the start folder has.

A server that announces itself in the network appears on the page "Found" with its address filled in, when the package `network_discovery` is installed.

## Good to know

The share of every NAS, of Windows and of Samba. CustosHome speaks SMB 2.1 to 3.1.1, signs everything and encrypts it when the server can (SMB 3); the test says when it cannot. The old SMB 1 is not spoken, and nobody signs in as guest: a share without a user does not work.

## Tools

They appear as `smb.files.<tool>`, with rights per connection.

- **`list`, `read`, `download`** (reading): open to a new connection. `read` returns text files up to 1 MB. `download` gives the assistant an address of CustosHome, good for 10 minutes and for this one file; whoever has the address can get the file.
- **`store`** (create; to replace a file also change): asks you each time and shows name, size and place. An existing file is replaced only when the request says so.
- **`change`** (create folders, move, delete, each its own right): asks you first. A folder is deleted only when it is empty. There is no recycle bin.

A new connection does not see `store` and `change`; allow them under **Rights**. There you can also set reading to ask first.

## Limits

- Files up to 200 MB. Your reverse proxy must pass on `/upload/` and `/download/` and allow files of this size.
- The environment of the chat must be allowed to reach the address of CustosHome. If it is not, you drop a file to store into the request yourself, and open a download in the browser.
- The assistant reaches nothing outside the start folder. Where links on the server lead is for the server to decide.
- Sign-in with user and password (NTLMv2), not with Kerberos. A server that allows only Kerberos does not work.
