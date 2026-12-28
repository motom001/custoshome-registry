# Changelog

## 0.3.2

- Inside, the package is built on the code kit of basis-app instead of helpers of its own. Its tools answer as before; a very long list that has to be shortened now always shows as many entries as fit.

## 0.3.1

- An answer that says why a tool could not do its job (a refused sign-in, a system that cannot be reached, an input that does not fit) is marked as failed: the assistant sees an error, and the connection test shows it red.

## 0.3.0

- Several connections: one installed package reaches several Nginx Proxy Managers, each with its own name, address and sign-in, and the assistant tells them apart (`instances: many`, ADR 0004 of basis-app). The connection you have keeps its settings.

## 0.2.2

- Every tool has a German description too; the German catalogue page shows it instead of the English one.

## 0.2.1

- The description and the changes come in German too (`README.de.md`, `CHANGELOG.de.md`); CustosHome shows them when its interface is German.

## 0.2.0

- CustosHome recognises this package by its Docker image and suggests it on the page "Found" with the address filled in.

## 0.1.0

- First version: hosts, one host in detail, streams, certificates, access lists and an overview through the API of Nginx Proxy Manager. Read only.
