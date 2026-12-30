# Changelog

## 0.2.0

- A ZIP file now goes through CustosHome: the assistant sends it to an address of CustosHome, you see its name and size and allow it, and CustosHome passes it on. If the assistant cannot reach that address, you drop the file into the request. DomusPagina no longer has to be reachable from the internet for this.

## 0.1.0

- First version: passes the tools of DomusPagina's MCP server through. Reading tools are open to a new connection; publishing, restarting and going back ask for confirmation per call.
