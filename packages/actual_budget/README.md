# Actual Budget

Lets your assistant read and keep your budget in [Actual Budget](https://actualbudget.org): what is left for groceries, what the car cost this year, which transactions still have no category. It adds and corrects transactions, sorts them into categories and moves money between envelopes, and it keeps schedules and rules. Every change shows a preview first and waits for your confirmation.

The package talks only to **your own Actual server**. Actual has no HTTP API of its own; its library loads the whole budget and syncs changes. The package does the same itself, in memory and only for the moment of a question, so no further container or bridge is needed. It works with envelope and tracking budgets, also with end-to-end encryption.

## Setting up

1. In Actual open the budget, then **Settings → API keys** (in the General tab under Security), and add a key only for CustosHome. It opens only the budgets you choose. Before version 26.12 Actual has no API keys; there the server password does it.
2. In CustosHome open the package and set:

| Setting                      | What                                                                                             |
| ---------------------------- | ------------------------------------------------------------------------------------------------ |
| Address of the Actual server | the address you open Actual with, e.g. `http://192.168.1.3:5006`                                 |
| API key or password          | the key from step 1; CustosHome keeps it sealed, the assistant never sees it                     |
| Budget                       | name or Sync ID of the budget; only needed when the key opens more than one                      |
| Encryption password          | only with end-to-end encryption; CustosHome keeps it sealed, the assistant never sees it, either |

3. In the rights matrix of CustosHome allow the tools that change something, if you want them. Create, change and delete are separate rights.

For several budgets add one connection each. With `https` and a self-signed certificate, check and trust its fingerprint in the Settings tab of the package.

## Tools

| Tool                                | What it does                                                                                                 |
| ----------------------------------- | ------------------------------------------------------------------------------------------------------------ |
| `actual_budget.budgets.list`        | budgets on the server, and which one is used                                                                 |
| `actual_budget.accounts.list`       | accounts with balance and cleared balance                                                                    |
| `actual_budget.transactions.list`   | transactions by account, category, payee, text, dates or amount, with number and sum                         |
| `actual_budget.budget.get`          | a month: budgeted, spent and left for each category, what is still to budget                                 |
| `actual_budget.categories.list`     | category groups and categories with their notes                                                              |
| `actual_budget.payees.list`         | payees, how often they were used and what for                                                                |
| `actual_budget.reports.get`         | spending and income over a period by category, group, payee, account or month                                |
| `actual_budget.rules.list`          | rules in words, and which belong to a schedule                                                               |
| `actual_budget.schedules.list`      | planned and recurring transactions with rhythm and end, what is overdue                                      |
| `actual_budget.transactions.change` | add, change and delete up to 100 transactions at once, with splits and transfers                             |
| `actual_budget.budget.change`       | set and move amounts, copy last month, keep overspending in the category, hold money for next month          |
| `actual_budget.setup.change`        | create, rename, close and merge accounts, categories and payees; write notes; up to 200 changes at once      |
| `actual_budget.schedules.change`    | add, change and delete up to 100 schedules at once: amount, payee, account, next date, rhythm, weekends, end |
| `actual_budget.rules.change`        | add, change and delete up to 100 rules at once, with conditions and actions                                  |

## Good to know

- **All or nothing:** when one entry of a list does not fit, nothing is changed. Everything else that goes with a change, such as the other side of a transfer or the parts of a split, goes along.
- **Undo:** Actual's own undo does not know changes of the package. Make a backup in Actual (Settings, Export data) before large changes.
- **Rules** of Actual are not applied to transactions the package adds. The preview says when a transaction has no category and where the last one with this payee went.
- **Tidying up payees:** merging, renaming and deleting many of them, also mixed, is one call with one confirmation (`many`). The changes run in order, so a payee can first take in others and then get its clean name. If some do not fit, nothing is changed and you see all the reasons at once.
- **Schedules:** what you do not name stays as it is, so the end of several instalments can be changed in one go. When only the end changes, the coming date stays, too, also one that is overdue. An end after a number of times counts from the first day; a new date starts the count anew.
- **Rules that belong to a schedule** are neither changed nor deleted by `rules.change`; change the schedule instead. Rules that split transactions or use templates get new actions only in Actual.
- **Money going out is negative,** as in Actual. "This month" and "today" follow the clock in UTC.
- **Not possible** with the package: bank sync, importing files, budget templates, rules that split transactions, deleting accounts (they are closed instead).
- Each question loads the budget anew; with 33,000 transactions that took about a third of a second. Checked with Actual 26.12.
