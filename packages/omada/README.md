# Omada

Lets your assistant look after your TP-Link Omada network: is the internet line online, and how good is it; which gateway, switch or access point is not connected; which devices are in the network now, over which Wi-Fi and with which signal; how the Wi-Fi networks, VLANs, switch ports, firewall and VPN are set up; which firmware is due; what the controller warned about. Where you allow it, it also changes something: blocks a client, restarts a device, switches a Wi-Fi network or a switch port on or off. Every change is shown first and runs only after you confirm it.

The package has only eight tools, so you allow each one once in your assistant. Two of them reach the whole Open API of your controller (about 2,500 endpoints on version 6), one to search and read, one to change.

The package talks to the Omada controller **in the home network** (software controller or OC200/OC300) through its Open API. Nothing goes through the Omada cloud.

## Setting up

1. In the controller open **Global View → Settings → Platform Integration → Open API** and add a new application: mode **Client**, role **Viewer** (only reads) or **Admin** (the two change tools work too), site privileges for the sites the assistant may see.
2. Copy the **client secret**; the controller shows it only once. Under **View** you find the client ID and the interface access address.
3. In CustosHome, open the package and set:

| Setting                   | What                                                                                   |
| ------------------------- | -------------------------------------------------------------------------------------- |
| Address of the controller | the interface access address, e.g. `https://192.168.1.10:8043` (OC200: `https://<IP>`) |
| Client ID                 | from step 2                                                                            |
| Client secret             | from step 2; CustosHome keeps it sealed, the assistant never sees it                   |
| Omada ID                  | only if the package says the controller does not name it; on the same page             |

4. The controller shows a self-signed certificate: in the package settings, check the certificate of the address and trust it. From then on only exactly that certificate is accepted.

## Tools

| Tool                       | Kind   | What it answers or does                                                                                                                                                                                                                                                    |
| -------------------------- | ------ | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `omada.network.overview`   | read   | per site: internet line (online, IP, provider, latency, loss), devices connected, clients, problems                                                                                                                                                                        |
| `omada.devices.list`       | read   | gateways, switches, access points with state, IP, uptime, CPU, memory, firmware, uplink; with `device` one in detail (radios, channels, WAN ports, newer firmware)                                                                                                         |
| `omada.clients.list`       | read   | clients connected now; with `known` offline ones too; with `client` one in detail (VLAN, channel, SNR, rate limit, fixed IP)                                                                                                                                               |
| `omada.discovery.findings` | read   | MAC and IP address of every connected client, for the page "Found" of CustosHome                                                                                                                                                                                           |
| `omada.logs.list`          | read   | alerts (or events) of the last hours                                                                                                                                                                                                                                       |
| `omada.network.read`       | read   | one `area`: sites, Wi-Fi networks, networks and VLANs, switch ports, firmware; settings (internet, firewall, ACLs, port forwardings, routes, DHCP, DNS, VPN, profiles …); statistics (traffic, channels, interference, rogue APs …)                                        |
| `omada.api.read`           | read   | the whole Open API: `find` searches the description the controller serves itself, `path` reads any GET endpoint                                                                                                                                                            |
| `omada.network.change`     | change | one `action`: block or unblock, rename or reconnect a client; restart, locate or update a device; switch a Wi-Fi network on or off; change a switch port or restart its PoE                                                                                                |
| `omada.api.change`         | change | any POST, PUT, PATCH or DELETE of the Open API; the preview shows what the endpoint holds now                                                                                                                                                                              |
| `omada.service.items`      | read   | says for the controller, every gateway, switch and access point and every internet line whether it works and why not, with the running firmware and the newer one the controller reports                                                                                   |
| `omada.service.sensors`    | read   | counts the clients (wired, Wi-Fi, guests) and the connected devices, names the missing ones, gives latency and packet loss of every internet line, and counts for each access point its connected clients and the Wi-Fi networks it sends. Without names of Wi-Fi networks |
| `omada.service.wifi`       | read   | counts the clients of every Wi-Fi network, with the name of the network. A tool of its own, so you can keep the names to yourself under Rights                                                                                                                             |

The Wi-Fi networks an access point sends are those switched on for it in the controller. Whether one of its radios is off, or a schedule pauses a network, is not part of that number. An access point that is not connected has no numbers, and the networks are asked for the first 60 connected access points.

Change tools ask for your confirmation on every call and are logged; a new connection of an assistant starts without them. Wi-Fi passwords, VPN keys, RADIUS secrets, the sign-in data of the provider (PPPoE) and other secrets of the network are never shown (they read `(hidden)`), also not by `omada.api.read`.

Client lists show the devices of everyone in the home. Who may read them decides the rights matrix of CustosHome.
