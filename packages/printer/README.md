# Printers

Lets your assistant read the printers in your home network: whether a printer is idle, printing or stopped and why (out of paper, paper jam, a cover open), how much ink or toner is left, and which jobs wait in the queue. It changes nothing: every tool only reads.

The package speaks **IPP**, the Internet Printing Protocol, directly with the printer in the home network. Almost every network printer of the last ten years speaks it (IPP Everywhere, AirPrint, Mopria), and so does a print server with CUPS. Nothing goes through a cloud of the maker.

## Setting up

1. Find the address of the printer in the home network, for example in your router or on the printer's display.
2. In CustosHome, open the package and set:

| Setting                | What                                                                                                                                         |
| ---------------------- | -------------------------------------------------------------------------------------------------------------------------------------------- |
| Address of the printer | e.g. `http://192.168.1.40:631/ipp/print`; without a path the package uses `/ipp/print`. A queue of CUPS: `http://<cups>:631/printers/<name>` |
| Second, third printer  | optional, the same for up to two more printers                                                                                               |
| User name, password    | only if the printer or CUPS asks for a sign-in to show its queue; most need none. The password stays sealed, the assistant never sees it     |

A printer that only answers over `https://` shows a certificate of its own: confirm it once in the Settings tab of the package.

## Tools

| Tool                    | What it answers                                                                                    |
| ----------------------- | -------------------------------------------------------------------------------------------------- |
| `printer.status.get`    | model, location, idle, printing or stopped, the reasons in plain words, jobs waiting, ink or toner |
| `printer.supplies.list` | each ink, toner, drum or waste supply with its level in percent and whether it is low              |
| `printer.jobs.list`     | the jobs waiting (up to 20 per printer), or with `completed` the last finished ones                |

Each tool takes `printer`: the number of the printer in the settings (1 to 3) or part of its name, model or location. Without it, all printers answer.

The package sends only the IPP operations Get-Printer-Attributes and Get-Jobs. Cancelling or holding a job follows later as a tool that writes, with a preview and a confirmation.
