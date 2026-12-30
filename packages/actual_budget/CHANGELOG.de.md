# Änderungen

## 0.3.0

- Empfänger, Kategorien, Gruppen, Konten und Notizen: bis zu 200 Änderungen in einem Aufruf mit einer Vorschau und einer Bestätigung, auch gemischt (`setup.change` mit `many`). Bisher brauchte jede ihre eigene.
- Was in einer solchen Liste nicht passt, wird auf einmal genannt.

## 0.2.0

- Terminpläne lassen sich anlegen, ändern und löschen, bis zu 100 auf einmal: Name, Betrag, Empfänger, Konto, nächster Termin, Rhythmus, Wochenenden, Ende und ob Actual sie selbst bucht (`schedules.change`).
- Auch Regeln lassen sich anlegen, ändern und löschen (`rules.change`); solche, die zu einem Terminplan gehören, sind geschützt.
- Die Listen zeigen den ganzen Rhythmus und das Ende eines Terminplans und welche Regeln zu einem gehören.

## 0.1.0

- Erste Version: Konten, Buchungen, das Budget eines Monats, Auswertungen, Kategorien, Empfänger, Regeln und Terminbuchungen von Actual Budget; Buchungen mit Aufteilungen und Umbuchungen eintragen, ändern und löschen, Budgets verteilen sowie Konten, Kategorien, Empfänger und Notizen ändern, jeweils mit Vorschau. Arbeitet mit Umschlag-, Tracking- und Ende-zu-Ende-verschlüsselten Budgets.
