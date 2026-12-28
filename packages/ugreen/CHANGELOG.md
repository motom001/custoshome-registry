# Changelog

## 0.2.2

- An answer that says why a tool could not do its job (a refused sign-in, a system that cannot be reached, an input that does not fit) is marked as failed: the assistant sees an error, and the connection test shows it red.

## 0.2.1

- Every tool has a German description too; the German catalogue page shows it instead of the English one.

## 0.2.0

- States in words instead of codes: system, temperature, fans, storage pools, volumes and disks ("normal", "degraded", "warning" …).
- Disks name their real slot (`sata1`, `nvme1`) instead of "slot 0", and show their temperature again; a sleeping disk says "asleep".
- `ugreen.storage.list` adds the SMART readings of every disk that is awake: the last test, and for an NVMe SSD its wear, the life left and the data written in TB. No new tool, so an assistant asks for nothing new.

## 0.1.1

- The description and the changes come in German too (`README.de.md`, `CHANGELOG.de.md`); CustosHome shows them when its interface is German.

## 0.1.0

- First version: NAS overview (system, temperature, fans, load, memory) and storage (pools, volumes, disks with temperature) through the local API of UGOS. Read only.
