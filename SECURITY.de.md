# Sicherheit

[English](SECURITY.md) · **Deutsch**

## Eine Sicherheitslücke melden

Bitte **kein öffentliches Issue** für Sicherheitslücken. Melde sie vertraulich über GitHub: **Security → Report a vulnerability** in diesem Repository ([Private Vulnerability Reporting](https://github.com/motom001/custoshome-registry/security/advisories/new)). Meldungen auf Deutsch oder Englisch sind willkommen.

Hilfreich sind: betroffene Version, Schritte zum Nachstellen und was jemand damit erreichen kann. Wir bestätigen eine Meldung innerhalb von **3 Tagen**, beheben sie in einem Patch-Release und nennen sie in den Release-Notes, sobald die Korrektur draußen ist.

**Keine Belohnungen.** Dieses Projekt pflegt eine Person in ihrer Freizeit; es gibt kein Bug-Bounty-Programm. Für Meldungen gibt es kein Geld und keine Sachleistungen. Wer möchte, wird mit Einverständnis in den Release-Notes bzw. im Advisory genannt. Anfragen, die eine Zahlung zur Bedingung machen, beantworten wir nicht.

Hast du versehentlich ein Geheimnis oder personenbezogene Daten eingecheckt, sag es sofort: zuerst das Geheimnis austauschen, das Entfernen aus der Historie kommt danach.

## Unterstützte Versionen

Die CustosHome-Registry ist eine Vorschau vor 1.0. Korrekturen gibt es nur für die neueste Version; aktualisiere bitte, bevor du meldest.

## Was automatisch geprüft wird

| Was                                | Womit                                                        | Wann                                                           |
| ---------------------------------- | ------------------------------------------------------------ | -------------------------------------------------------------- |
| Unser Code (TypeScript, Workflows) | CodeQL (`security-extended`)                                 | jeder fertige Pull Request, jeder Push auf `main`, wöchentlich |
| Bibliotheken                       | Dependabot-Warnungen und -Updates, `npm audit` ab Stufe hoch | jeder Pull Request, wöchentlich                                |
| Lizenzen aller Abhängigkeiten      | Lizenzprüfung (passend zu Apache-2.0)                        | jeder Push mit Code                                            |
| Geheimnisse (Tokens, Passwörter)   | Secret Scanning mit Push-Schutz                              | jeder Push                                                     |

Die Funde stehen unter **Security** in diesem Repository (sichtbar für Personen mit Schreibrecht).

## Ein Paket prüfen

Der Katalog wird beim Veröffentlichen signiert, und die App prüft die Signatur und die SHA-256 jedes Archivs, bevor sie etwas installiert.
