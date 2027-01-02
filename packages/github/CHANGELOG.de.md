# Änderungen

## 0.10.0

- Die Repositorys zum Auswählen stehen in einer Tabelle mit Besitzer und Sichtbarkeit, zum Sortieren und Filtern. „Alle Repositorys des Tokens“ ist ein Schalter darüber. Was du ausgewählt hast, bleibt. Ein älteres CustosHome zeigt die einfache Liste wie bisher.

## 0.9.0

- **Alle Repositorys des Tokens:** „Erlaubte Repositorys“ darf leer bleiben. Dann zählt jedes Repository, das GitHub für den Token nennt, auch neue. Eine Verbindung mit eingetragenen Namen behält genau diese, bis du es änderst.
- **Aus einer Liste auswählen** unter „Erlaubte Repositorys“: Das Paket fragt GitHub, welche Repositorys es für den Token gibt, und zeigt sie zum Anhaken, private und archivierte gekennzeichnet. Von Hand eintragen geht weiterhin. Dafür braucht es ein CustosHome, das die Liste anbietet; ein älteres zeigt das Textfeld wie bisher.
- Dafür erreicht das Paket auch `https://api.github.com/user/repos`; CustosHome fragt beim Aktualisieren deshalb nach deiner Zustimmung.

## 0.8.0

- `service.items` und `service.security` melden auch Secret-Scanning-Warnungen und gemeldete Schwachstellen, die noch niemand geprüft hat, und `service.security` zählt die Befunde zur Codequalität. Secret Scanning und Codequalität brauchen die neuen, freiwilligen Token-Rechte Secret scanning alerts: read und Code quality: read; ohne sie ändert sich nichts.
- Das Paket fragt jetzt Secret-Scanning-Warnungen ab, immer ohne die Geheimnisse selbst. Weiter gibt es nur, wie viele es sind. Von einer gemeldeten Schwachstelle gibt es nur Kennung, Schwere und Link weiter, nicht den Titel.
- **Verbindung testen** sagt, ob die beiden freiwilligen Rechte da sind.

## 0.7.0

- `service.items` meldet auch offene Code-Scanning-Warnungen (CodeQL, Trivy …): Ein Repository mit offenen ist nicht mehr „ok“, und die Antwort sagt, wie viele es sind und wie viele davon kritisch oder hoch. Fehlt das Token-Recht oder steht die Antwort noch aus, steht auch das da.
- Neues Werkzeug `service.security`: zählt die offenen Code-Scanning-Warnungen jedes eingetragenen Repositorys und nennt sie, die schwersten zuerst, jeweils mit Schwere, Fundstelle und einem Link auf ihre Seite. Nötig ist das Token-Recht Code scanning alerts: read.
- CustosHome liest diese Warnungen etwa alle zehn Minuten. So darf ein Programm jede Minute fragen, ohne die Stundengrenze des Tokens aufzubrauchen.

## 0.6.0

- `service.sensors` nennt die Einträge hinter seinen Zahlen (`affected`): die offenen Dependabot-Warnungen mit Paket und Schwere und die offenen Pull Requests, die älter als 7 Tage sind, mit Titel und Alter in Tagen, jeweils mit einem Link auf ihre Seite. Höchstens 100 je Zahl, bei vielen Repositorys weniger; die Zahl bleibt vollständig.

## 0.5.0

- `service.sensors` zählt je Repository auch die offenen Pull Requests, die älter als 7 Tage sind (normal: keine), und die offenen Issues, die jünger als 24 Stunden sind.
- Neue Issues in 7 Tagen werden vollständig gezählt. Bisher blieb die Zahl bei 100 stehen. Lässt sich eine Zählung nicht beenden, ist der Wert unbekannt statt zu klein.
- Bei mehr als etwa vierzig Repositorys in einer Verbindung steht das Repository nicht mehr im Namen der Zahlen, damit alle in eine Antwort passen.

## 0.4.0

- Neue Werkzeuge `service.items` und `service.sensors`: offene Dependabot-Warnungen, offene Pull Requests, offene Issues und neue Issues jedes eingetragenen Repositorys und was hilft (`contents/service.yaml`), für Programme, die einen Haushalt überwachen. Nötig ist das CustosHome-Image vom selben Tag oder ein neueres.
- `service.sensors` zählt Pull Requests und Issues nur, wenn der Token auch die Rechte Pull requests: read und Issues: read hat.

## 0.3.1

- Jedes Werkzeug, das etwas ändert, sagt, welche Rechte es braucht, damit du sie unter Berechtigungen einzeln erlauben kannst: Kommentieren und ein Ruleset anlegen brauchen „Anlegen“, Bearbeiten und Schalten „Ändern“, GitHub Pages beides. Darf ein KI-Assistent hier schon etwas ändern, bestätigst du das einmal in der Zeile des Werkzeugs.

## 0.3.0

- Repo-Einstellungen: Sicherheitsfunktionen (Dependabot, private Meldungen, Secret Scanning mit Push Protection, Default Setup von Code Scanning), Rulesets und GitHub Pages eines Repositorys ansehen und ändern. Jeder der drei Bereiche hat einen eigenen Schalter in den Einstellungen der Verbindung, von Haus aus aus, und jede Änderung zeigt vorher den neuen und den alten Wert.
- Das Ändern braucht das Token-Recht „Administration: Read and write“; die Anleitung sagt, wie du es in einer zweiten Verbindung hältst.

## 0.2.0

- Repository Security Advisories: auflisten und lesen, und Titel, Beschreibung, Schwere oder CVSS-Vektor, Schwachstellentypen und betroffene Pakete ändern, nach einer Vorschau mit Alt und Neu und deiner Bestätigung. Was nicht veröffentlicht ist, steht als vertraulich da. Der Token braucht das Recht „Repository security advisories: Read and write“.
- Die Anleitung empfiehlt eine zweite Verbindung mit eigenem Token für weitreichende Rechte und sagt, wie du sie schließt und öffnest.
- Nimmt GitHub einen Wert nicht an, nennt die Antwort, was GitHub dazu sagt.

## 0.1.3

- Das Schließen und Wiederöffnen von Code-Scanning-Warnungen lässt sich jetzt erlauben: Das Werkzeug ist für KI-Assistenten gesperrt, bis seine eigene Zeile unter Berechtigungen gesetzt ist. Bisher konnte es niemand erlauben, der allein Admin ist.

## 0.1.2

- Der Verbindungstest nennt den einen Grund, warum etwas nicht lesbar ist: im Repository abgeschaltet, noch keine Ergebnisse oder ein fehlendes Recht. Ohne Enddatum sagt er, dass der Token wahrscheinlich nicht abläuft, und wo man nachsieht.
- Die Anleitung sagt, wie du das Schreiben erlaubst: Neue KI-Assistenten lesen zuerst nur.

## 0.1.1

- Am Feld „Erlaubte Repositorys“ steht ein ganzes Beispiel, und dass auch die Adresse eines Repositorys geht.
- Die Anleitung sagt, wann „Verbindung testen“ erscheint: nach dem ersten Speichern.

## 0.1.0

- Erste Version: liest Code-Scanning-Warnungen, Dependabot-Warnungen und Diskussionen der Repositorys aus den Einstellungen; kommentiert, antwortet und bearbeitet eigene Kommentare in Diskussionen nach Vorschau und Bestätigung; schließt und öffnet Code-Scanning-Warnungen, wenn es eingeschaltet ist. Mehrere Verbindungen, jede mit eigenem fein eingestellten Token und eigener Liste, und eine Warnung, bevor ein Token abläuft.
