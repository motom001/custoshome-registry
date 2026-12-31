# FRITZ!Box

Lets your assistant look after your AVM FRITZ!Box: is the internet online, how fast is the line, and which public address does it have; which Wi-Fi networks are on and how many devices use them; which devices are in the home network now, over LAN or Wi-Fi, and which are guests; how the mesh with its repeaters stands; which ports are forwarded; who called, who left a message; what the smart home outlets and radiator controls show; what the event log says; whether FRITZ!OS needs an update. Where you allow it, it also changes something: switches the guest Wi-Fi on, wakes a computer, blocks the internet for one device, switches an outlet, connects the internet anew or restarts the box. Every change is shown first and runs only after you confirm it.

The package has only four tools, so you allow each one once in your assistant. Two of them reach every action of TR-064 your FRITZ!Box offers, one to search and read, one to change.

The package talks to the FRITZ!Box **in the home network** through TR-064, the interface AVM offers for applications. Nothing goes through MyFRITZ! or another cloud. A FRITZ!Repeater or FRITZ!Powerline speaks TR-064 too; add each as its own connection.

## Setting up

1. In the FRITZ!Box open **Home Network → Network → Network Settings** and switch on **Allow access for applications** (TR-064).
2. Under **System → FRITZ!Box Users** add a user of its own for CustosHome with the right **FRITZ!Box settings**. For calls and the answering machine also give **Voice messages, fax messages, FRITZ!App Fon and call list**, for outlets and radiator controls **Smart Home**. Access from the internet is not needed.
3. In CustosHome, add a connection of the package and set:

| Setting                  | What                                                                                                  |
| ------------------------ | ----------------------------------------------------------------------------------------------------- |
| Address of the FRITZ!Box | TR-064 with its port: `https://192.168.178.1:49443` (or `http://192.168.178.1:49000`), or `fritz.box` |
| User name                | the user from step 2; empty only if your box signs in with its password alone                         |
| Password                 | the password of that user; CustosHome keeps it sealed, the assistant never sees it                    |

4. Over HTTPS the FRITZ!Box shows a self-signed certificate: in the settings of the connection, check the certificate of exactly this address (with port 49443) and trust it there. From then on only exactly that certificate is accepted. A certificate trusted elsewhere counts only where its names cover the address: the box's certificate names `fritz.box`, not always its IP address.

CustosHome recognises a FRITZ!Box on its page "Found" by its announcement in the network (SSDP), the title of its web page, or, only as a hint, the network card of AVM, and fills in the address.

## Tools

| Tool                       | Kind   | What it answers or does                                                                                                                                                                                                                                                                           |
| -------------------------- | ------ | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `fritzbox.overview`        | read   | model, FRITZ!OS and update, internet (since, type, IPv4 and IPv6, line speed), Wi-Fi networks, devices online, DECT handsets                                                                                                                                                                      |
| `fritzbox.devices.list`    | read   | devices of the home network with IP, MAC, LAN port or Wi-Fi, speed, guest, internet blocked; with `device` one in detail with its Wi-Fi signal                                                                                                                                                    |
| `fritzbox.box.read`        | read   | one `area`: system, internet, wlan, lan, mesh, ports, dect, smarthome, phone, calls, answering_machine, log, firmware; or the whole TR-064: `find` searches the actions of your box, `service` and `soap_action` read one                                                                         |
| `fritzbox.box.change`      | change | one `action`: Wi-Fi on or off, wake or rename a device, block or allow its internet, switch an outlet, connect anew, restart; `call` for any other action of TR-064                                                                                                                               |
| `fritzbox.service.items`   | read   | says whether the box answers, the internet is connected and the internet phone numbers are registered, and why not, with FRITZ!OS and the update the box itself reports. Says only how many numbers are not registered, not which                                                                 |
| `fritzbox.service.sensors` | read   | gives the speed of the line, the DSL noise margin, how long box and connection are up and how many devices are online. Without names and numbers                                                                                                                                                  |
| `fritzbox.service.wifi`    | read   | says for every Wi-Fi network whether it is on and how many devices it has, with its name. A tool of its own, so you can keep the names to yourself under Rights                                                                                                                                   |
| `fritzbox.service.phones`  | read   | says for every internet phone number whether it is registered at its provider and for every DECT handset whether it is connected, with full number and name. Whether IP phones are signed in at the box is not in TR-064. A tool of its own, so you can keep the numbers to yourself under Rights |

Change tools ask for your confirmation on every call and are logged; a new connection of an assistant starts without them. A factory reset is never done. Wi-Fi keys, passwords of telephony, DynDNS and VPN, PINs, the sign-in data of the provider and the session ids of the box are never shown (they read `(hidden)`), also not by a generic read.

Device lists, the call list and the answering machine show what belongs to everyone in the home. Who may read them decides the rights matrix of CustosHome.
