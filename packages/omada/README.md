# Omada

Lets your assistant read your TP-Link Omada network: is the internet line online, and how good is it; which gateway, switch or access point is not connected; which devices are in the network now, over which Wi-Fi and with which signal; what the controller warned about. It changes nothing: every tool only reads.

The package talks to the Omada controller **in the home network** (software controller or OC200/OC300) through its Open API. Nothing goes through the Omada cloud.

## Setting up

1. In the controller open **Global View → Settings → Platform Integration → Open API** and add a new application: mode **Client**, role **Viewer** (only reads), site privileges for the sites the assistant may see.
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

| Tool                     | What it answers                                                                                     |
| ------------------------ | --------------------------------------------------------------------------------------------------- |
| `omada.network.overview` | per site: internet line (online, IP, provider, latency, loss), devices connected, clients, problems |
| `omada.devices.list`     | gateways, switches, access points with state, IP, uptime, CPU, memory, firmware, uplink             |
| `omada.clients.list`     | clients connected now: IP, Wi-Fi network, access point and signal, or wired port; time and traffic  |
| `omada.logs.list`        | alerts (or events) of the last hours                                                                |

Client lists show the devices of everyone in the home. Who may read them decides the rights matrix of CustosHome.
