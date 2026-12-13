# Nginx Proxy Manager

Lets your assistant read your Nginx Proxy Manager: where `cloud.home.example` points to, which host Nginx refuses and why, which certificate runs out next, which hosts are open to everyone and which sit behind an access list. It changes nothing: every tool only reads.

The package talks to Nginx Proxy Manager **in the home network**, through the API of its admin interface (port 81), with a user only for CustosHome. Nothing goes through a cloud. Plain Nginx without Nginx Proxy Manager has no such API and is not covered.

## Setting up

1. In Nginx Proxy Manager, open **Users → Add User**. Give it a name such as "CustosHome", a made-up e-mail address of your own (e.g. `custos@home.example`), and leave **Administrator** off.
2. Under **Permissions** of this user choose **Item visibility: All items**, and **View only** for Proxy Hosts, Redirection Hosts, 404 Hosts, Streams, Access Lists and Certificates.
3. Set a password for the user (**Change Password**). Leave two-factor sign-in off for this user: CustosHome signs in on its own.
4. In CustosHome, open the package and set:

| Setting                        | What                                                                              |
| ------------------------------ | --------------------------------------------------------------------------------- |
| Address of Nginx Proxy Manager | the admin interface, e.g. `http://192.168.1.3:81`                                 |
| E-mail address                 | the e-mail address of the user from step 1                                        |
| Password                       | the password from step 3; CustosHome keeps it sealed, the assistant never sees it |

With `https` and a self-signed certificate, check and trust its fingerprint in the Settings tab of the package.

## Tools

| Tool                    | What it answers                                                                                         |
| ----------------------- | ------------------------------------------------------------------------------------------------------- |
| `npm.hosts.list`        | proxy hosts with target, redirections, 404 hosts; https, certificate, access list, off or refused       |
| `npm.hosts.get`         | one host: target, certificate and when it runs out, HTTPS, HTTP/2, HSTS, websockets, locations, errors  |
| `npm.streams.list`      | TCP and UDP streams, incoming port and target                                                           |
| `npm.certificates.list` | certificates, soonest to run out first, with days left and how many hosts use each                      |
| `npm.access_lists.list` | access lists: how many users, which addresses are allowed or denied, how many hosts use each            |
| `npm.system.info`       | version, how many hosts and streams, which are off or refused by Nginx, the next certificate to run out |

Custom Nginx configuration of a host is never read out, since it may hold passwords or tokens; the package only says that there is one. User names and passwords of access lists never show either. Switching hosts on or off and renewing certificates follow later, each with a preview and a confirmation.

## Deutsch

Lässt deinen Assistenten deinen Nginx Proxy Manager lesen: wohin `cloud.home.example` zeigt, welchen Host Nginx ablehnt und warum, welches Zertifikat als Nächstes abläuft, welche Hosts für alle offen sind und welche hinter einer Zugriffsliste liegen. Es ändert nichts: Jedes Werkzeug liest nur.

Das Paket spricht mit Nginx Proxy Manager **im Heimnetz**, über die API seiner Admin-Oberfläche (Port 81), mit einem eigenen Benutzer für CustosHome. Nichts geht über eine Cloud. Reines Nginx ohne Nginx Proxy Manager hat keine solche API und ist nicht abgedeckt.

**Einrichten:** In Nginx Proxy Manager unter **Users → Add User** einen Benutzer „CustosHome“ mit einer ausgedachten eigenen E-Mail-Adresse anlegen, **Administrator** aus. Unter **Permissions** **Item visibility: All items** und **View only** für Proxy Hosts, Redirection Hosts, 404 Hosts, Streams, Access Lists und Certificates wählen. Ein Passwort setzen (**Change Password**), die Zwei-Faktor-Anmeldung für diesen Benutzer aus lassen. In CustosHome beim Paket **Adresse von Nginx Proxy Manager** (z. B. `http://192.168.1.3:81`), **E-Mail-Adresse** und **Passwort** eintragen; CustosHome hält das Passwort versiegelt, der Assistent sieht es nie.

**Werkzeuge:** Hosts auflisten (Filter Art, Teil von Domain oder Ziel), Host anzeigen, Streams auflisten, Zertifikate auflisten (das zuerst ablaufende zuerst), Zugriffslisten auflisten, Nginx-Proxy-Manager-Überblick. Eigene Nginx-Konfiguration eines Hosts wird nie ausgelesen, weil sie Passwörter oder Tokens enthalten kann; das Paket sagt nur, dass es eine gibt. Hosts an- oder ausschalten und Zertifikate erneuern folgen später, jeweils mit Vorschau und Bestätigung.
