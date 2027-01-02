# DomusVigil

Lässt deinen Assistenten [DomusVigil](https://github.com/motom001/domusvigil) über CustosHome fragen, wie es dem Zuhause geht: was kaputt oder auffällig ist, wie es jedem Dienst geht, welche Updates es gibt und was früher gestört war. Dafür gelten die Rechte-Matrix und das Protokoll von CustosHome. Das Paket liest nur.

## Einrichten

**Du brauchst ein DomusVigil, das neuer ist als 0.2.0.** Version 0.2.0 und ältere haben keinen MCP-Server: Dort lässt sich kein Schlüssel anlegen, und **Verbindung testen** schlägt fehl.

1. Leg in der Werkbank von DomusVigil einen Schlüssel an. Er wird nur einmal gezeigt und darf nur lesen. Es gibt einen Schlüssel; ein neuer ersetzt den alten sofort.
2. Installiere dieses Paket in CustosHome, trag die Adresse ein (zum Beispiel `http://192.168.1.40:3000`, ohne `/mcp`) und füg den Schlüssel ein. Er wird versiegelt gespeichert und nie wieder gezeigt.
3. **Verbindung testen** zeigt, ob CustosHome DomusVigil mit dem Schlüssel erreicht.

## Werkzeuge

Sie heißen `domusvigil.home.<werkzeug>` und sind für eine neue Verbindung offen.

| Werkzeug           | Zeigt                                                                           | Eingabe           |
| ------------------ | ------------------------------------------------------------------------------- | ----------------- |
| `list_open_faults` | was gerade kaputt oder auffällig ist, Kaputtes zuerst                           | `service`         |
| `list_services`    | den Zustand jedes Dienstes, mit der Zahl seiner Auffälligkeiten und Updates     | keine             |
| `list_updates`     | neuere Versionen, mit der laufenden Version                                     | `service`         |
| `list_history`     | beendete Störungen, neueste zuerst, aus den letzten 100, die DomusVigil aufhebt | `service`, `days` |

`service` ist die Kennung eines Dienstes aus `list_services`; sie bleibt gleich, auch wenn der Dienst umbenannt wird.

Die Antworten sind JSON mit deutschen Feldnamen, zum Beispiel `zustand`, `seit` und `grund`. Jede sagt, wann DomusVigil zuletzt geprüft hat und ob das veraltet ist. `weitere` ist die Zahl der Einträge, die in einer langen Antwort fehlen.

Auffälligkeiten, die jemand kennt oder stumm geschaltet hat, werden nur gezählt. Notizen kommen mit, Namen von Personen nicht.

## Kein Kreis

DomusVigil holt seine Daten aus CustosHome, über `service.items.list` und `service.sensors.list`. Dieses Paket trägt zu beiden nichts bei, sonst würde DomusVigil sich selbst überwachen. Erlaube dem Schlüssel, den DomusVigil in CustosHome benutzt, dieses Paket nicht.
