# EMQX

Lets your assistant look into your MQTT broker EMQX: which devices are connected, who listens to a topic, what a sensor last reported, why a device does not show up in Home Assistant. It can listen to a topic for a while and, after you confirmed, send a message or clean up old ones.

The package talks to EMQX **in the home network**, through the API of its dashboard (port 18083). Nothing goes through a cloud. It works with EMQX Enterprise 6 (`emqx/emqx-enterprise`) and the open source EMQX 5.8 (`emqx/emqx`). Other brokers such as Mosquitto have no such API and are not covered.

## Setting up

1. Open the dashboard of EMQX, e.g. `http://192.168.1.4:18083`, and there **System → API Key → Create**.
2. Give the key a name such as "CustosHome" and choose the role:
   - **Viewer** if the assistant should only read. EMQX itself then refuses every change.
   - **Administrator** if it should also listen to topics, send messages, delete, ban or switch rules.
   - The open source EMQX has no roles; every key may do everything there.
3. EMQX shows the **Secret Key** only once. Copy both into the settings of the package:

| Setting         | What                                                           |
| --------------- | -------------------------------------------------------------- |
| Address of EMQX | the dashboard, e.g. `http://192.168.1.4:18083`, without a path |
| API key         | the API key from step 2                                        |
| Secret key      | CustosHome keeps it sealed; the assistant never sees it        |

With `https` and a self-signed certificate, check and trust its fingerprint in the Settings tab of the package.

## Tools that read

| Tool                        | What it answers                                                                                      |
| --------------------------- | ---------------------------------------------------------------------------------------------------- |
| `emqx.system.info`          | version, uptime, how many clients and messages, ports, licence, alarms                               |
| `emqx.clients.list`         | clients with user, address, since when they are connected or offline, dropped messages               |
| `emqx.clients.get`          | one client: connection, keep-alive, messages, what it listens to                                     |
| `emqx.subscriptions.list`   | who listens to what; with a topic, who would get a message on it                                     |
| `emqx.retained.list`        | retained messages (the last state devices left in the broker), with their content if wanted          |
| `emqx.retained.get`         | one retained message in full                                                                         |
| `emqx.home_assistant.check` | what devices announce to Home Assistant: broken entries, offline devices, commands nobody listens to |
| `emqx.topics.heard`         | what a recording heard: how many messages per topic, the newest with content                         |
| `emqx.access.list`          | how clients sign in, users, the rules for topics, who is banned                                      |
| `emqx.rules.list`           | rules with their SQL, connectors, actions and whether they are connected                             |

## Tools that change something

Each shows first what would happen and waits for your yes. Creating, changing, deleting and executing are separate rights.

| Tool                      | What it does                                                                                                          |
| ------------------------- | --------------------------------------------------------------------------------------------------------------------- |
| `emqx.topics.listen`      | lets EMQX record what is sent to a topic, for 1 minute to 24 hours, or deletes a recording                            |
| `emqx.messages.publish`   | sends a message, once or retained; the preview names who would get it and what it replaces                            |
| `emqx.retained.delete`    | deletes retained messages, silently or telling those who listen, so that Home Assistant removes a device that is gone |
| `emqx.clients.disconnect` | disconnects a client; most devices connect again by themselves                                                        |
| `emqx.access.change`      | bans a client, a user or an address, or lifts the ban                                                                 |
| `emqx.rules.change`       | switches a rule on or off, connects a connector again                                                                 |

## Good to know

- **A message can switch something at once:** a lamp, a lock, a heating. What CustosHome sends goes past the rules for topics that hold for your devices.
- **Listening** uses the log trace of EMQX. The messages are kept in a file of EMQX until the recording is deleted, readable for everybody who may use its dashboard. EMQX shortens long content (after about 1,000 characters, in EMQX 5.8 after 100) and leaves some out when several hundred messages come within a second.
- **Passwords and keys** in messages (`password`, `token`, `network_key` …) are hidden by the name of their field. A secret under another name shows.
- **Not possible on purpose:** creating MQTT users or changing their passwords, since the password would pass through the assistant; creating, editing or deleting rules and connectors; deleting all retained messages at once.
