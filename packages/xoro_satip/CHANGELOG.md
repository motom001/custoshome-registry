# Changelog

## 0.2.3

- An answer that says why a tool could not do its job (a refused sign-in, a system that cannot be reached, an input that does not fit) is marked as failed: the assistant sees an error, and the connection test shows it red.

## 0.2.2

- A SAT>IP server is recognised by its SSDP answer (`urn:ses-com:device:SatIPServer:1`) on the page "Found" of CustosHome. Other SAT>IP servers answer the same; the package reads only the Xoro.

## 0.2.1

- Every tool has a German description too; the German catalogue page shows it instead of the English one.

## 0.2.0

- The settings "User name of the proxy" and "Password of the proxy" are gone: CustosHome reaches the Xoro at its local address. Values saved for them are no longer sent and disappear the next time the settings are saved.

## 0.1.1

- The description and the changes come in German too (`README.de.md`, `CHANGELOG.de.md`); CustosHome shows them when its interface is German.

## 0.1.0

- First version: tuners and overview of a Xoro SAT>IP Server 8100 through the status its web interface loads. Read only.
