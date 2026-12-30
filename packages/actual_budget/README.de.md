# Actual Budget

Damit liest und pflegt dein Assistent dein Budget in [Actual Budget](https://actualbudget.org): was für Lebensmittel noch übrig ist, was das Auto dieses Jahr gekostet hat, welche Buchungen noch keine Kategorie haben. Er trägt Buchungen ein und berichtigt sie, ordnet sie Kategorien zu und verschiebt Geld zwischen den Umschlägen, und er pflegt Terminpläne und Regeln. Jede Änderung zeigt zuerst eine Vorschau und wartet auf deine Bestätigung.

Das Paket spricht nur mit **deinem eigenen Actual-Server**. Actual hat selbst keine HTTP-API; seine Bibliothek lädt das ganze Budget und gleicht Änderungen ab. Genau das macht das Paket selbst, im Arbeitsspeicher und nur für den Moment einer Frage, es braucht also keinen weiteren Container und keine Brücke. Es arbeitet mit Umschlag- und mit Tracking-Budgets, auch mit Ende-zu-Ende-Verschlüsselung.

## Einrichten

1. Öffne in Actual das Budget, dann **Einstellungen → API keys** (im Reiter „Allgemein“ unter „Sicherheit“; Actual zeigt den Eintrag noch auf Englisch), und lege einen Schlüssel nur für CustosHome an. Er öffnet nur die Budgets, die du auswählst. Vor Version 26.12 hat Actual keine API-Schlüssel; dort geht das Serverpasswort.
2. Öffne in CustosHome das Paket und trage ein:

| Einstellung                 | Was                                                                                                   |
| --------------------------- | ----------------------------------------------------------------------------------------------------- |
| Adresse des Actual-Servers  | die Adresse, unter der du Actual öffnest, z. B. `http://192.168.1.3:5006`                             |
| API-Schlüssel oder Passwort | der Schlüssel aus Schritt 1; CustosHome hält ihn versiegelt, der Assistent sieht ihn nie              |
| Budget                      | Name oder Sync-ID des Budgets; nur nötig, wenn der Schlüssel mehr als eines öffnet                    |
| Verschlüsselungspasswort    | nur bei Ende-zu-Ende-Verschlüsselung; CustosHome hält es versiegelt, auch das sieht der Assistent nie |

3. Erlaube in der Rechtematrix von CustosHome die Werkzeuge, die etwas ändern, wenn du sie möchtest. Anlegen, Ändern und Löschen sind eigene Rechte.

Für mehrere Budgets legst du je eine Verbindung an. Bei `https` mit selbst signiertem Zertifikat prüfst und bestätigst du den Fingerabdruck im Reiter „Einstellungen“ des Pakets.

## Werkzeuge

| Werkzeug                            | Was es tut                                                                                                                              |
| ----------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------- |
| `actual_budget.budgets.list`        | Budgets auf dem Server und welches genutzt wird                                                                                         |
| `actual_budget.accounts.list`       | Konten mit Saldo und bestätigtem Saldo                                                                                                  |
| `actual_budget.transactions.list`   | Buchungen nach Konto, Kategorie, Empfänger, Text, Zeitraum oder Betrag, mit Anzahl und Summe                                            |
| `actual_budget.budget.get`          | ein Monat: je Kategorie geplant, ausgegeben und übrig, was noch zu verteilen ist                                                        |
| `actual_budget.categories.list`     | Kategoriegruppen und Kategorien mit ihren Notizen                                                                                       |
| `actual_budget.payees.list`         | Empfänger, wie oft und wofür sie vorkommen                                                                                              |
| `actual_budget.reports.get`         | Ausgaben und Einnahmen eines Zeitraums nach Kategorie, Gruppe, Empfänger, Konto oder Monat                                              |
| `actual_budget.rules.list`          | Regeln in Worten und welche zu einem Terminplan gehören                                                                                 |
| `actual_budget.schedules.list`      | geplante und wiederkehrende Buchungen mit Rhythmus und Ende, was überfällig ist                                                         |
| `actual_budget.transactions.change` | bis zu 100 Buchungen auf einmal eintragen, ändern und löschen, mit Aufteilungen und Umbuchungen                                         |
| `actual_budget.budget.change`       | Beträge setzen und verschieben, Vormonat übernehmen, Überziehung mitnehmen, Geld für den nächsten Monat zurückhalten                    |
| `actual_budget.setup.change`        | Konten, Kategorien und Empfänger anlegen, umbenennen, schließen und zusammenführen; Notizen schreiben; bis zu 200 Änderungen auf einmal |
| `actual_budget.schedules.change`    | bis zu 100 Terminpläne auf einmal anlegen, ändern und löschen: Betrag, Empfänger, Konto, nächster Termin, Rhythmus, Wochenenden, Ende   |
| `actual_budget.rules.change`        | bis zu 100 Regeln auf einmal anlegen, ändern und löschen, mit Bedingungen und Aktionen                                                  |

## Gut zu wissen

- **Alles oder nichts:** Passt ein Eintrag einer Liste nicht, wird nichts geändert. Was zu einer Änderung gehört, etwa die andere Seite einer Umbuchung oder die Teile einer Aufteilung, geht mit.
- **Rückgängig:** Das Rückgängig von Actual kennt die Änderungen des Pakets nicht. Mach vor großen Änderungen eine Sicherung in Actual (Einstellungen, Daten exportieren).
- **Regeln** von Actual werden auf Buchungen, die das Paket einträgt, nicht angewendet. Die Vorschau sagt, wenn eine Buchung keine Kategorie hat und wohin die letzte mit diesem Empfänger ging.
- **Empfänger aufräumen:** Viele zusammenführen, umbenennen und löschen, auch gemischt, ist ein Aufruf mit einer Bestätigung (`many`). Die Änderungen laufen der Reihe nach; so kann ein Empfänger erst andere aufnehmen und dann seinen sauberen Namen bekommen. Passt etwas nicht, wird nichts geändert, und du siehst alle Gründe auf einmal.
- **Terminpläne:** Was du nicht nennst, bleibt, wie es ist; so lässt sich das Ende mehrerer Raten in einem Zug ändern. Ändert sich nur das Ende, bleibt auch der nächste Termin, selbst ein überfälliger. Ein Ende nach einer Anzahl zählt ab dem ersten Tag; ein neues Datum beginnt die Zählung neu.
- **Regeln, die zu einem Terminplan gehören,** ändert und löscht `rules.change` nicht; ändere dafür den Terminplan. Regeln, die Buchungen aufteilen oder Vorlagen nutzen, bekommen neue Aktionen nur in Actual.
- **Geld, das hinausgeht, ist negativ,** wie in Actual. „Dieser Monat“ und „heute“ richten sich nach der Uhr in UTC.
- **Nicht möglich** mit dem Paket: Bankabgleich, Dateien importieren, Budgetvorlagen, Regeln, die Buchungen aufteilen, Konten löschen (sie werden stattdessen geschlossen).
- Jede Frage lädt das Budget neu; mit 33.000 Buchungen dauerte das etwa eine Drittelsekunde. Geprüft mit Actual 26.12.
