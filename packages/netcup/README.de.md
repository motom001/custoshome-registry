# netcup

Verbindet dein Kundenkonto bei [netcup](https://www.netcup.com). Vorerst geht es um **DNS**: Das Paket listet deine Domains und Einträge und stellt einen einzelnen Eintrag auf eine neue Adresse um, zum Beispiel wenn dein Internetanschluss eine andere bekommt. Ein Skript in Home Assistant kann das von selbst erledigen, wie DynDNS, und erreicht nur die Einträge, die du nennst.

Das Paket spricht mit den Schlüsseln deines Kontos direkt mit netcup, ein weiteres Programm ist nicht nötig. [netcup CCP (Panel)](../netcup_ccp) ist für alle, die das Panel netcup-ccp betreiben: Es liest dort Domains, Server, Websites und Mail-Einstellungen und ändert nichts.

## Zwei Systeme bei netcup

netcup zieht die Domains seiner Kunden nach und nach von selbst auf **CloudDNS** um. Jedes System hat eine eigene API:

| Die Domain liegt auf                                                          | Im CCP hat sie den Reiter | API                                      |
| ----------------------------------------------------------------------------- | ------------------------- | ---------------------------------------- |
| CloudDNS                                                                      | CloudDNS                  | REST-API, mit einem **API-Key**          |
| den älteren Nameservern (`root-dns`, `second-dns` und `third-dns.netcup.net`) | DNS                       | Legacy-API, mit einem **Legacy-API-Key** |

Bei jedem Aufruf fragt das Paket netcup, wo die Domain liegt, und nimmt den passenden Weg. Zieht netcup deine Domain um, musst du an deinem Skript nichts ändern. netcup sagt, dass die Legacy-API wegfällt, nennt aber kein Datum; sind alle deine Domains umgezogen, kannst du die drei Legacy-Felder leeren.

## Einrichten

1. Im CCP von netcup unter **Stammdaten → API** einen **API-Key** anlegen. Er ist in jedem Fall nötig: Er listet deine Domains.
2. Liegt eine Domain noch nicht auf CloudDNS, dort auch einen **Legacy-API-Key** und ein **API-Passwort** anlegen.
3. Den Eintrag einmal im CCP anlegen, zum Beispiel `home` mit dem Typ A. Das Paket ändert Einträge, es legt keine an und löscht keine.
4. Die Schlüssel in den Einstellungen des Pakets eintragen und speichern. Danach unter **Einträge, die geändert werden dürfen** die Einträge auswählen: **Aus einer Liste auswählen** zeigt sie als Tabelle zum Sortieren und Filtern, und der Schalter darüber gibt alle frei, auch künftige.

| Einstellung                          | Was                                                                                                  |
| ------------------------------------ | ---------------------------------------------------------------------------------------------------- |
| API-Schlüssel                        | der Schlüssel der REST-API aus Schritt 1                                                             |
| Kundennummer                         | nur für die Legacy-API                                                                               |
| Legacy-API-Key                       | nur für die Legacy-API                                                                               |
| Legacy-API-Passwort                  | nur für die Legacy-API; nicht das Passwort des CCP                                                   |
| Einträge, die geändert werden dürfen | einer je Zeile, etwa `A home.example.org`. Leer: Niemand kann etwas ändern. `*`: alle, auch künftige |

CustosHome hält die Schlüssel versiegelt; weder der Assistent noch dein Skript sieht sie. Bei netcup reicht ein Schlüssel für das ganze Kundenkonto; erst die Liste der Einträge beschränkt ihn auf einen. Sind alle freigegeben, entscheiden allein die Berechtigungen in CustosHome, wer sie ändern darf.

## Werkzeuge

| Werkzeug              | Art    | Was es beantwortet oder tut                                                                                                                                                  |
| --------------------- | ------ | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `netcup.domains.list` | Lesen  | die Domains und ob sie auf CloudDNS liegen                                                                                                                                   |
| `netcup.dns.list`     | Lesen  | die Einträge einer `domain` mit Typ, vollem Namen, Wert und TTL und welche sich ändern lassen; Filter nach `type` oder `query`                                               |
| `netcup.dns.set`      | Ändern | gibt dem Eintrag `name` vom Typ `type` (ohne Angabe A) einen neuen Wert (`value`), auf CloudDNS auch eine neue `ttl`. Steht der Wert schon da, bekommt netcup keine Änderung |

`dns.set` ändert nichts und sagt warum, wenn der Eintrag nicht in den Einstellungen steht, nicht existiert, mehrfach existiert oder der Wert nicht passt, etwa das `0.0.0.0` eines Routers ohne Verbindung.

## Ein Skript in Home Assistant

1. In CustosHome unter **Mein Konto** einen API-Schlüssel anlegen, der ändern darf. Unter **Berechtigungen** in der Spalte dieses Schlüssels das Lesen von `fritzbox.overview` und das Ändern mit `netcup.dns.set` **ohne Nachfrage** erlauben und alles andere abschalten.
2. In `secrets.yaml` von Home Assistant: `custoshome_key: "Bearer bas_key_…"`.
3. In `configuration.yaml`, mit deiner Adresse, deinem Eintrag und deinen Verbindungen:

```yaml
rest_command:
  custoshome_internet:
    url: http://192.168.1.10:8080/rest/v1/fritzbox/@default/overview
    headers: { Authorization: !secret custoshome_key }
    timeout: 60
  custoshome_dns:
    url: http://192.168.1.10:8080/rest/v1/netcup/@netcup/dns/set
    method: post
    headers: { Authorization: !secret custoshome_key }
    content_type: application/json
    payload: '{"name": "home.example.org", "type": "A", "value": "{{ ip }}"}'
    timeout: 60

automation:
  - alias: DNS-Eintrag aktuell halten
    mode: single
    triggers:
      - trigger: time_pattern
        minutes: "/5"
    actions:
      - action: rest_command.custoshome_internet
        response_variable: box
      - variables:
          ip: "{{ ((box.content.data | default({}, true)).internet | default({}, true)).ipv4 | default('', true) if box.status == 200 and box.content is mapping else '' }}"
      - condition: template
        value_template: "{{ ip != '' }}"
      - action: rest_command.custoshome_dns
        data: { ip: "{{ ip }}" }
        response_variable: dns
      - if: "{{ dns.status != 200 or dns.content.failed | default(false) }}"
        then:
          - action: persistent_notification.create
            data:
              title: DNS-Eintrag nicht geändert
              message: "{{ dns.content.text | default(dns.content) }}"
```

Der Teil nach `@` ist der Kurzname der Verbindung. `/rest/v1/openapi.json` zeigt die genauen Adressen, die dein Schlüssel verwenden darf.

Der Aufruf darf alle paar Minuten laufen: Solange die Adresse gleich bleibt, bekommt netcup keine Änderung. Jeder Aufruf braucht einige der 180 Anfragen pro Minute, die netcup je Kundenkonto erlaubt.

## Gut zu wissen

- **Wie lange andere die alte Adresse sehen,** hängt an der TTL. Auf CloudDNS hat jeder Eintrag seine eigene; 300 Sekunden passen für eine Adresse, die wechselt. Auf den älteren Nameservern gibt es eine für die ganze Zone, und nur das CCP ändert sie.
- **IPv6:** Die Adresse in `fritzbox.overview` ist die der FRITZ!Box selbst. Sie führt nicht zu einem Server dahinter, der hat eine eigene.
- **TXT, MX und andere Typen** werden gelistet, aber nicht geändert.
