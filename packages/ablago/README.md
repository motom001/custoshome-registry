# Ablago

Lets your assistant read [Ablago](https://github.com/motom001/dms), the document filing of the home, through CustosHome: "when can I cancel the electricity contract?", "what is still open?", "what does the rental contract say about pets?". Ablago has no MCP server of its own, so this package reads its API `/api/v1` with a key of the level **read only**, in the home network, never through a cloud. It changes nothing.

## Set up

1. In Ablago open **My account → Interfaces → API keys** and create a key, for example `CustosHome`, with the right **read only**. Leave **Read passwords** unticked. Best for an account that may read only what the assistant should see: the key never sees more than its account.
2. Copy the key (`dms_…`); Ablago shows it only once.
3. In CustosHome install this package and enter under **Settings** the address (for example `http://192.168.1.50:8080`, without `/api`) and the key. The key is stored sealed and never shown again.

## Tools

All tools only read. A new connection sees them; the rights matrix decides who may use them.

| Tool                    | What it does                                                                                              |
| ----------------------- | --------------------------------------------------------------------------------------------------------- |
| `ablago.overview.get`   | new post, folders to do, overdue deadlines; numbers only                                                  |
| `ablago.folders.search` | searches titles, fields, notes and the full text of documents, optionally of one folder type              |
| `ablago.folders.get`    | one folder: fields in plain words, documents, notes, open tasks, planned reminders, folders pointing here |
| `ablago.tasks.list`     | open tasks of the key's account, deadlines and reminders first by date, overdue marked                    |
| `ablago.inbox.list`     | the folders under "To do" with what is open                                                               |
| `ablago.documents.text` | the text of one document, in pieces of 20,000 characters                                                  |
| `ablago.types.list`     | the folder types with their fields                                                                        |

`ablago.documents.text` with `compact: true` suits bank statements, where most of the text is spaces. The number of `|` before an amount says its column:

```text
Date  Text  | Paid out | Paid in | Balance
24.01  Groceries  | 5.99 | | 863.52
29.01  Salary  | | 150.00 | 1,013.52
```

Password fields never leave Ablago: the package never asks for them and leaves them out of every answer. The full text of a document does reach the assistant when it asks for it; give the key to an account that reads only what the assistant may see.
