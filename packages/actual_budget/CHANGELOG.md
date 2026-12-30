# Changelog

## 0.3.0

- Payees, categories, groups, accounts and notes: up to 200 changes in one call with one preview and one confirmation, also mixed (`setup.change` with `many`). Before, each needed its own.
- What does not fit in such a list is told all at once.

## 0.2.0

- Schedules can be added, changed and deleted, up to 100 at once: name, amount, payee, account, next date, rhythm, weekends, end and whether Actual enters them itself (`schedules.change`).
- Rules can be added, changed and deleted, too (`rules.change`); those that belong to a schedule are protected.
- The lists show the whole rhythm and the end of a schedule, and which rules belong to one.

## 0.1.0

- First version: accounts, transactions, the budget of a month, reports, categories, payees, rules and schedules of Actual Budget; adding, changing and deleting transactions with splits and transfers, budgeting, and changing accounts, categories, payees and notes, each with a preview. Works with envelope, tracking and end-to-end encrypted budgets.
