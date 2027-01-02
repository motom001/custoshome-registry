# Changelog

## 0.3.2

- Name and description say that this package needs the netcup-ccp panel. The package `netcup` talks to netcup directly.

## 0.3.1

- An answer that says why a tool could not do its job (a refused sign-in, a system that cannot be reached, an input that does not fit) is marked as failed: the assistant sees an error, and the connection test shows it red.

## 0.3.0

- Several connections: one installed package reaches several netcup accounts, each with its own name, address and sign-in, and the assistant tells them apart (`instances: many`, ADR 0004 of basis-app). The connection you have keeps its settings.

## 0.2.4

- Descriptions of tool inputs with a comma are no longer cut at it; the cut-off part had added unknown keys to the input schema.

## 0.2.3

- The read token says that you choose it yourself and where it goes, with a link to the set-up steps.

## 0.2.2

- Every tool has a German description too; the German catalogue page shows it instead of the English one.

## 0.2.1

- The description and the changes come in German too (`README.de.md`, `CHANGELOG.de.md`); CustosHome shows them when its interface is German.

## 0.2.0

- CustosHome recognises this package by its Docker image and suggests it on the page "Found" with the address filled in.

## 0.1.0

- First version: customer accounts, domains, DNS records, where DNS changes have arrived, mail check, servers, websites and an overview, read from your own netcup-ccp panel with its read token. Read only.
