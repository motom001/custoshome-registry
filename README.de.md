# custoshome-registry

Der signierte Paketkatalog von [CustosHome](https://github.com/motom001/custoshome). Jedes Paket verbindet ein System des Zuhauses (Docker, Nginx Proxy Manager, Omada, ein NAS, Home Assistant, Homey …) und bringt seine Werkzeuge mit.

[English](README.md) · **Deutsch**

## So funktioniert es

- Jedes Paket liegt in einem eigenen Ordner, mit Manifest, seinen Texten auf Englisch und Deutsch und seinem Code.
- Ein Workflow prüft jedes Paket, baut den Katalog und signiert ihn. CustosHome installiert nur Pakete aus einem Katalog, dessen Signatur es vertraut.
- Schema, Signatur, Prüfungen und Paket-Läufer kommen aus `@basis-app/packages`, denselben Werkzeugen, die jeder Katalog der Familie nutzt (Ablago, DomusVox, CustosHome). Nur was CustosHome eigen ist, bleibt hier.

## Stand

Frühe Planung. Es gibt noch keine Pakete.

## Regeln

- Pakete beginnen nur lesend. Ein Werkzeug, das etwas ändert, muss fragen, bevor es handelt.
- Niemals persönliche Daten: keine Adressen, Geräte-IDs, Tokens oder Schlüssel in Paketen, Tests oder Beispielen.
- Wie wir arbeiten: [AGENTS.de.md](AGENTS.de.md).

## Lizenz

[Apache-2.0](LICENSE)
