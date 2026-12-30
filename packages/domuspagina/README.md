# DomusPagina

Lets your assistant look after the small pages of your home through CustosHome: read their files, publish a new version, look into the log. [DomusPagina](https://github.com/motom001/domuspagina) runs all these pages in one container; its tools come with the rights matrix, the confirmations and the log of CustosHome.

## Set up

1. In DomusPagina open **Workbench → Assistant** and create a key (`dpai_…`). It is shown only once.
2. In CustosHome install this package, fill in the address (for example `http://192.168.1.40:3000`, without `/mcp`) and paste the key. It is stored sealed and never shown again.
3. **Test connection** shows whether CustosHome reaches DomusPagina with the key.

## Tools

They appear as `domuspagina.sites.<tool>`.

- **Reading** (`list_sites`, `list_files`, `read_file`, `show_log`): open to a new connection.
- **Changing** (`publish_files`, `upload_link`, `restart_site`, `go_back`): a new connection does not see them. Allow them in the rights matrix; then each call shows a preview and waits for your confirmation.

`publish_files` sends only the changed files. For a whole ZIP file `upload_link` gives an address that is good once and for ten minutes; the ZIP file goes straight to DomusPagina, not through CustosHome. A new version takes over only once it answers, and the versions before stay.

The assistant cannot remove a page and never sees secret settings such as keys; a person fills those in in DomusPagina.
