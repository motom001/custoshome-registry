# Changelog

## 0.4.0

- `documents.text` has a new input `compact`: the text comes without the spaces of the page layout and without empty lines, so a bank statement needs far fewer calls. Columns of amounts (money out, money in, balance) are set apart with `|`, an empty one too. Where the columns are not clear, the lines stay aligned and lose only what is blank in all of them. Without `compact` nothing changes.

## 0.3.1

- An answer that says why a tool could not do its job (a refused sign-in, a system that cannot be reached, an input that does not fit) is marked as failed: the assistant sees an error, and the connection test shows it red.

## 0.3.0

- Several connections: one installed package reaches several Ablagos, each with its own name, address and sign-in, and the assistant tells them apart (`instances: many`, ADR 0004 of basis-app). The connection you have keeps its settings.

## 0.2.6

- `documents.text` returns only the content of the document as text, without a header of name and language and without the hint where to go on; the language is a field of its own (`data.language`, `null` when Ablago knows none), where to go on stays in `data.next`. Without content (no text yet, `from` past the end) the text is empty and the reason is in `data.note`.

## 0.2.5

- Descriptions of tool inputs with a comma are no longer cut at it; the cut-off part had added unknown keys to the input schema.

## 0.2.4

- The API key links straight to My account, Interfaces, API keys in your Ablago.

## 0.2.3

- Every tool has a German description too; the German catalogue page shows it instead of the English one.

## 0.2.2

- The description and the changes come in German too (`README.de.md`, `CHANGELOG.de.md`); CustosHome shows them when its interface is German.

## 0.2.1

- CustosHome also recognises the complete image `ghcr.io/motom001/dms-komplett` on its page "Found".

## 0.2.0

- CustosHome recognises this package by its Docker image and suggests it on the page "Found" with the address filled in.

## 0.1.0

- First version: reads Ablago through its API `/api/v1` with a read-only key. Seven tools: overview, search folders, show a folder, open tasks and deadlines, folders to do, the text of a document, folder types. Never passwords.
