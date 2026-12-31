# Files over NFS

Lets your assistant work with files on your NAS and servers over **NFS**: "Put this document into Invoices on the NAS", "What is in the folder Contracts?", "Get me the power bill of last year". One connection per server.

## Set up

1. On the server, share the folder over NFS for the address of CustosHome only, with the right to write if files are to be stored.
2. Install this package in CustosHome and add a connection with server, shared folder, start folder and the numbers of user and group (`id <user>` on the server shows them).
3. **Test connection** shows whether CustosHome gets in and how many entries the start folder has.

A server that announces itself in the network appears on the page "Found" with its address filled in, when the package `network_discovery` is installed.

## Good to know

**NFS has no password and no encryption:** the server trusts the address of CustosHome, and the files can be read along on the way. Use it only at home, and take SMB or SFTP when the server offers them.

If the test says that CustosHome may not mount the folder, allow its address and ports above 1024: `insecure` in `/etc/exports`, on many NAS "allow connections from non-privileged ports".

## Tools

They appear as `nfs.files.<tool>`, with rights per connection.

- **`list`, `read`, `download`** (reading): open to a new connection. `read` returns text files up to 1 MB. `download` gives the assistant an address of CustosHome, good for 10 minutes and for this one file; whoever has the address can get the file.
- **`store`** (create; to replace a file also change): asks you each time and shows name, size and place. An existing file is replaced only when the request says so.
- **`change`** (create folders, move, delete, each its own right): asks you first. A folder is deleted only when it is empty. There is no recycle bin.

A new connection does not see `store` and `change`; allow them under **Rights**. There you can also set reading to ask first.

## Limits

- Files up to 200 MB. Your reverse proxy must pass on `/upload/` and `/download/` and allow files of this size.
- The environment of the chat must be allowed to reach the address of CustosHome. If it is not, you drop a file to store into the request yourself, and open a download in the browser.
- The assistant reaches nothing outside the start folder. Links on the server are not followed.
- NFS version 3 over TCP. A server that offers only version 4, or only Kerberos, does not work.
