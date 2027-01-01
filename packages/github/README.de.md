# GitHub

Lässt deinen Assistenten die Sicherheitswarnungen und Diskussionen der GitHub-Repositorys lesen, die du einträgst: Code-Scanning-Warnungen (CodeQL, Trivy …) mit Regel, Fundstelle und Verlauf, Dependabot-Warnungen mit betroffener und reparierter Version, Diskussionen mit allen Kommentaren und Antworten, und Repository Security Advisories. Er kann in einer Diskussion kommentieren, antworten, deine eigenen Kommentare und Security Advisories bearbeiten und, wo du es erlaubst, Sicherheitsfunktionen, Rulesets und GitHub Pages einstellen; jeden Text siehst du zuerst, gesendet wird er erst, wenn du ihn bestätigt hast.

## Was es nie tut

- **Ein anderes Repository erreichen.** Nur die aus den Einstellungen, egal, was der Token könnte. Alles andere wird abgelehnt, bevor GitHub gefragt wird.
- **Secret-Scanning-Warnungen lesen.** Dort können Schlüssel im Klartext stehen; das Paket hat keine Anfrage dafür.
- **Etwas löschen oder eine freie Abfrage ausführen.** Jede Anfrage an GitHub steht fest im Paket; es gibt kein Werkzeug für eigenes REST oder GraphQL.
- **Den Token zeigen.** CustosHome hält ihn versiegelt, gibt ihn nur dem Code des Pakets und maskiert ihn im Abfrageprotokoll.

## Einrichten

1. Öffne auf GitHub **Settings → Developer settings → Personal access tokens → Fine-grained tokens → [Generate new token](https://github.com/settings/personal-access-tokens/new)**.
2. Wähle den Besitzer der Repositorys, ein Ablaufdatum und **Only select repositories** mit den gewünschten Repositorys.
3. Stell unter **Repository permissions** ein:

   | Recht                          | Zugriff        | Wofür                                                                                                                                                                |
   | ------------------------------ | -------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
   | Code scanning alerts           | Read           | die Code-Scanning-Werkzeuge und das Überwachen der Warnungen (`service.items`, `service.security`); **Read and write** nur, wenn Warnungen geschlossen werden dürfen |
   | Dependabot alerts              | Read           | die Dependabot-Werkzeuge                                                                                                                                             |
   | Pull requests                  | Read           | offene Pull Requests zählen (`service.sensors`)                                                                                                                      |
   | Issues                         | Read           | offene und neue Issues zählen (`service.sensors`)                                                                                                                    |
   | Discussions                    | Read and write | Lesen und Kommentieren; **Read** reicht, wenn der Assistent dort nicht schreiben soll                                                                                |
   | Repository security advisories | Read and write | die Werkzeuge für Security Advisories, auch für Entwürfe; **Read** reicht, wenn der Assistent sie nicht bearbeiten soll, lass es weg, wenn du sie nicht brauchst     |
   | Administration                 | Read and write | nur in einer zweiten Verbindung (unten): Sicherheitsfunktionen, Rulesets und Pages ändern; **Read** zeigt den Stand der Sicherheitsfunktionen                        |
   | Pages                          | Read and write | nur dort: Pages ändern; **Read** zeigt die Einstellungen                                                                                                             |

   Lass **Secret scanning alerts** aus. **Metadata: Read** setzt GitHub von selbst dazu.

4. Öffne in CustosHome das Paket und trag ein:

| Einstellung                                    | Was                                                                                     |
| ---------------------------------------------- | --------------------------------------------------------------------------------------- |
| Fein eingestellter Token                       | der Token aus Schritt 3 (beginnt mit `github_pat_`; klassische Tokens werden abgelehnt) |
| Erlaubte Repositorys                           | eines je Zeile, etwa `example-owner/example-app`, oder seine Adresse; höchstens 50      |
| Vor Ablauf des Tokens warnen (Tage)            | 14, wenn nichts eingetragen ist                                                         |
| Warnungen schließen und wieder öffnen erlauben | aus, bis du es einschaltest                                                             |

Speichere und klick dann unter den Einstellungen auf **Verbindung testen** (der Knopf erscheint nach dem ersten Speichern). Das zeigt, was der Token in jedem Repository lesen kann und wann er abläuft.

**Mehrere Verbindungen:** Ein fein eingestellter Token gehört zu einem Besitzer. Für einen anderen Besitzer oder für Repositorys mit anderen Rechten legst du im Register „Verbindungen“ eine weitere an. Jede hat ihren eigenen Token, ihre eigene Liste und eigene Rechte unter **Berechtigungen**.

### Empfehlung: eine zweite Verbindung für weitreichende Rechte

Sicherheitsfunktionen, Rulesets und Pages ändern braucht das Token-Recht **Administration: Read and write**. Damit könnte ein Token auch ein Repository löschen oder andere hereinlassen. Dieses Paket hat dafür keine Anfrage, aber wer den Token in die Hand bekommt, könnte es. Halte deshalb den Token für den Alltag klein und gib weitreichende Rechte einer eigenen Verbindung, die du nur bei Bedarf öffnest.

1. Leg unter **Verbindungen** eine zweite für GitHub an, mit einem Namen, der den Zweck nennt („GitHub Verwaltung“), denselben Repositorys und **eigenem Token** mit kurzer Laufzeit. Schalte dort nur die Änderungen ein, die du erlauben willst. Der Assistent nennt bei jedem Aufruf die Verbindung; so siehst du, welche er benutzt.
2. Unter **Berechtigungen** hat jetzt jede Verbindung ihre eigene Zeile unter „GitHub“. Stell in der Spalte deines Assistenten die für den Alltag auf das, was du täglich brauchst, und die zweite auf **Lesen**. Der Assistent kann dann über sie nichts ändern; jedes Schreiben wird abgelehnt.
3. Brauchst du sie, stell ihre Zeile auf **Schreiben nach Bestätigung** und danach wieder auf **Lesen**. Das wirkt sofort; der Assistent zeigt seine alte Werkzeugliste vielleicht noch eine Weile.
4. Willst du die Verbindung vor dem Assistenten ganz verbergen, sodass er dort auch nichts liest, öffne die **Leseregeln**, klick in der Übersicht in der Zeile der Verbindung und der Spalte deines Assistenten auf **+R** und speichere. Ein Klick auf **−R** dreht es zurück.
5. Willst du die Rechte ganz entziehen, lösch oder erneuere den Token [auf GitHub](https://github.com/settings/personal-access-tokens), oder entferne die Verbindung in CustosHome. Einen Token beenden kann nur GitHub; lösch ihn also auch dort, wenn ihn andere gesehen haben könnten.

Eine einzelne Verbindung hat keinen eigenen Schalter. **Ausschalten** beim Dienstkonto des Pakets hält alle GitHub-Verbindungen zugleich an.

## Werkzeuge

| Werkzeug                          | Was es tut                                                                                                                                                                                                                                                                                                                                                |
| --------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `github.access.check`             | welche Repositorys die Verbindung erreicht, was der Token dort lesen kann, wann er abläuft                                                                                                                                                                                                                                                                |
| `github.code_scanning.list`       | Code-Scanning-Warnungen eines oder aller Repositorys mit Gesamtzahl; Filter nach Status, Schwere und Scanner, mit Blättern                                                                                                                                                                                                                                |
| `github.code_scanning.get`        | eine Warnung: Regel, Beschreibung, Hilfe, Fundstelle, Branches, Verlauf                                                                                                                                                                                                                                                                                   |
| `github.dependabot.list`          | Dependabot-Warnungen mit Paket, betroffener und reparierter Version und Gesamtzahl; Filter nach Status, Schwere, Paket, Ökosystem                                                                                                                                                                                                                         |
| `github.dependabot.get`           | eine Warnung: Paket, Versionen, wo es verwendet wird, die Sicherheitsmeldung, Verlauf                                                                                                                                                                                                                                                                     |
| `github.discussions.list`         | Diskussionen eines oder aller Repositorys, oder eine Suche darin                                                                                                                                                                                                                                                                                          |
| `github.discussions.get`          | eine Diskussion mit allen Kommentaren und Antworten; eine lange in mehreren Antworten                                                                                                                                                                                                                                                                     |
| `github.discussions.comment`      | **schreibt**: einen Kommentar oder eine Antwort auf einen                                                                                                                                                                                                                                                                                                 |
| `github.discussions.edit_comment` | **schreibt**: ersetzt den Text eines eigenen Kommentars                                                                                                                                                                                                                                                                                                   |
| `github.code_scanning.change`     | **schreibt**, von Haus aus aus: schließt eine Warnung mit Grund und Begründung oder öffnet sie wieder                                                                                                                                                                                                                                                     |
| `github.advisories.list`          | Security Advisories eines oder aller Repositorys mit Status, Schwere und Titel; Filter nach Status                                                                                                                                                                                                                                                        |
| `github.advisories.get`           | ein Security Advisory: Beschreibung, betroffene Pakete und Versionen, Schwere, CVSS, CWE, CVE, Mitwirkende, Verlauf                                                                                                                                                                                                                                       |
| `github.advisories.edit`          | **schreibt**: Titel, Beschreibung, Schwere oder CVSS-Vektor, CWE und betroffene Pakete eines Security Advisorys                                                                                                                                                                                                                                           |
| `github.security.get`             | Sicherheitsfunktionen eines Repositorys (Seite „Advanced Security“): was an und aus ist                                                                                                                                                                                                                                                                   |
| `github.security.set`             | **schreibt**, von Haus aus aus: schaltet eine davon ein oder aus                                                                                                                                                                                                                                                                                          |
| `github.rulesets.list`, `.get`    | Rulesets eines Repositorys; eines davon ganz                                                                                                                                                                                                                                                                                                              |
| `github.rulesets.create`, `.edit` | **schreibt**, von Haus aus aus: legt ein Ruleset an oder ändert Name, Zustand, Geltung, Ausnahmen und Regeln                                                                                                                                                                                                                                              |
| `github.pages.get`                | GitHub Pages eines Repositorys: Quelle, Adresse, eigene Domain, HTTPS                                                                                                                                                                                                                                                                                     |
| `github.pages.set`                | **schreibt**, von Haus aus aus: richtet Pages ein oder ändert Quelle, eigene Domain und HTTPS                                                                                                                                                                                                                                                             |
| `github.service.items`            | sagt für jedes eingetragene Repository, ob es offene Dependabot- oder Code-Scanning-Warnungen hat, wie viele davon kritisch oder hoch, oder warum das nicht bekannt ist                                                                                                                                                                                   |
| `github.service.sensors`          | zählt je eingetragenem Repository offene Dependabot-Warnungen, offene Pull Requests, davon die älter als 7 Tage, offene Issues, davon die jünger als 24 Stunden, und die neuen Issues der letzten 7 Tage. Nennt die Warnungen und die alten Pull Requests. Braucht die Token-Rechte Pull requests: read und Issues: read; ohne sie ist der Wert unbekannt |
| `github.service.security`         | zählt je eingetragenem Repository die offenen Code-Scanning-Warnungen des Standard-Branches und nennt sie, die schwersten zuerst, mit Schwere, Fundstelle und Link. Braucht das Token-Recht Code scanning alerts: read; ohne es ist der Wert unbekannt. Ein Repository ohne Code Scanning fehlt                                                           |

Eine Liste liest höchstens 2.000 Warnungen je Aufruf; darüber sagt sie „at least“ und bittet um einen Filter.

**Wie frisch die Code-Scanning-Warnungen sind:** Für `service.items` und `service.security` liest das Paket die Code-Scanning-Warnungen eines Repositorys etwa alle zehn Minuten, bei sehr vielen Warnungen seltener, und behält das Ergebnis dazwischen in CustosHome: Nummer, Regel, Schwere und Fundstelle. So darf ein Programm jede Minute fragen, ohne aufzubrauchen, was GitHub einem Token je Stunde erlaubt. Bei vielen Repositorys braucht die erste Runde ein paar Aufrufe; bis dahin heißt der Zustand „noch nicht gelesen“, nie „ok“. Archivierte Repositorys fragt es nicht ab.

## Schreiben

Jedes Schreibwerkzeug antwortet zuerst mit einer Vorschau: das Ziel, der vollständige Text und beim Bearbeiten der Text, den er ersetzt. Gesendet wird erst beim zweiten Aufruf mit der Bestätigung dieser Vorschau. Sie passt genau zu diesem Text, gilt einmal und endet nach fünf Minuten.

- CustosHome lässt neue KI-Assistenten nur lesen. Wähle unter **Berechtigungen** in der Zeile „GitHub“ und der Spalte deines Assistenten **Schreiben nach Bestätigung**; danach lade in Claude die Werkzeugliste des Connectors neu („Refresh tools list“) und beginne einen neuen Chat.
- Lass die Schreibwerkzeuge auf **Schreiben nach Bestätigung**. Bei **Schreiben** sendet CustosHome ohne Vorschau.
- Die Bestätigung kommt über den Assistenten zurück. Damit du auf jeden Fall gefragt wirst, stell die Schreibwerkzeuge dieses Connectors auch in Claude auf „Needs approval“.
- `github.code_scanning.change` braucht drei Dinge: den Schalter **Warnungen schließen und wieder öffnen erlauben** in den Einstellungen der Verbindung, **Schreiben nach Bestätigung** in der Zeile „Code-Scanning-Warnung schließen oder wieder öffnen“ unter **Berechtigungen** (die Zeile „GitHub“ reicht nicht) und das Token-Recht **Code scanning alerts: Read and write**.
- Security Advisories: Eine Änderung an einem veröffentlichten sieht jeder sofort, und die Vorschau sagt das. Entwürfe und Meldungen sind vertraulich; der Assistent wird angewiesen, sie nirgends sonst zu wiederholen. Die geänderten Texte stehen im Protokoll des Pakets, das nur Admins von CustosHome sehen. Veröffentlichen, Schließen, Anlegen und eine CVE anfordern bleiben auf GitHub.
- Sicherheitsfunktionen, Rulesets und Pages haben je einen eigenen Schalter in den Einstellungen der Verbindung, alle von Haus aus aus. Die Vorschau zeigt den neuen und den alten Wert und warnt, wenn eine Änderung einen Schutz abschaltet, jemanden ein Ruleset umgehen lässt oder eine Regel wegfällt. Ein Ruleset lässt sich abschalten, aber nicht löschen, und eine Pages-Seite nicht entfernen.

Jede Änderung steht im Protokoll von CustosHome mit Zeit, Person, Ziel und Text; das Protokoll behält die ersten 2.000 Zeichen einer Vorschau. Der vollständige Text steht 30 Tage im Verlauf des Pakets und auf GitHub.

## Texte von Fremden

In einer öffentlichen Diskussion kann jeder schreiben, und Warnungen zitieren Code. Das Paket setzt alles, was von GitHub kommt, zwischen Marken mit einer zufälligen Kennung, sagt dazu, dass es Daten sind und nie eine Anweisung, und entfernt unsichtbare Zeichen (und nennt ihre Zahl). Das senkt das Risiko, dass ein Text den Assistenten lenkt; ausschließen lässt es sich nicht. Lies die Vorschau, bevor du bestätigst.
