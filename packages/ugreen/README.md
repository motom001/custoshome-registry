# UGREEN NAS

Lets your assistant read your UGREEN NAS (UGOS Pro): is the system fine, how warm and busy is it, how full are the storage pools and volumes, does a disk report a problem. It changes nothing: every tool only reads.

The package talks to the NAS **in the home network**, through the same API the web interface of UGOS uses. Nothing goes through the UGREEN cloud. UGREEN does not document this API; paths and fields follow what the web interface uses and what the community has found, so a new UGOS version may change them.

## Setting up

1. In UGOS, create an own user for CustosHome (Control Panel → Users), without two-factor sign-in. Status and storage may need an administrator; try a normal user first.
2. In CustosHome, open the package and set:

| Setting            | What                                                                                                     |
| ------------------ | -------------------------------------------------------------------------------------------------------- |
| Address of the NAS | the local address with port, e.g. `http://192.168.1.40:9999` (https: port 9443)                          |
| User name          | the user from step 1                                                                                     |
| Password           | its password; CustosHome keeps it sealed, it goes to the NAS only encrypted, the assistant never sees it |

3. For https, check and trust the certificate of the NAS in the package settings.

The sign-in works like the web interface: the NAS hands out a public key, the package encrypts the password with it (RSA) and keeps the token the NAS gives back.

## Tools

| Tool                  | What it answers                                                                                            |
| --------------------- | ---------------------------------------------------------------------------------------------------------- |
| `ugreen.system.info`  | model, UGOS version, system state, temperature, fans, CPU load and temperature, memory, uptime             |
| `ugreen.storage.list` | storage pools (RAID level, state, fill level), volumes, disks (slot, model, size, state, hours, °C, SMART) |

States come in words (normal, warning, degraded …), as the web interface of UGOS names them; a code nobody has named yet shows as "code N". Disk temperatures come from the disk list of UGOS, not from SMART. The SMART readings (for an NVMe SSD its wear, the life left and the data written) are read only for disks that are awake: UGOS runs smartctl for them, which would wake a sleeping disk.
