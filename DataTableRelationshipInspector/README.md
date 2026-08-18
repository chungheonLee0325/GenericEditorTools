# Data Table Relationship Inspector

An Editor-only Unreal Engine 5.5 plugin for declaring, inspecting, and validating Data Table relationships without project-specific table classes or naming conventions.

Create a **Data Table Relationship Profile** Data Asset and explicitly list table aliases and relationships. Open **Window > Data Table Relationships**, choose the profile, and scan it.

The table-browser workspace provides:

- profile-free browsing of every project `UDataTable`, with an optional profile-only filter;
- profile table aliases and project-wide table-name/path search;
- favorites plus back/forward reference navigation;
- a read-only full row/column grid with numeric/text sorting;
- visible-column and search-column selection, automatic initial widths, and session width overrides;
- forward `__REF` and reverse `__REV` relationship overlays next to their source key;
- unresolved-row filtering, grouped cell context actions, cell detail/copy actions, CSV export, import-source opening, relationship-draft copy, and stock Data Table Editor navigation for both the current row and relationship targets;
- explicit warning feedback for failed table loads, CSV writes, and missing or unopenable import sources;
- Alt+Left/Right, Ctrl+Z/Y, Enter, Ctrl+C, and mouse back/forward navigation shortcuts;
- an expandable diagnostics list backed by the same typed evaluator.

The plugin does not reproduce project-specific localization dictionaries, reward policies, source-code evidence, Excel-directory conventions, or hard-coded table inference.

## Relationship profile

- A table entry maps an alias to a soft `UDataTable` reference.
- A relationship maps one or more source key paths to the same number of target key paths.
- Keys are typed tuples; components are never concatenated with a delimiter.
- Reverse references are built from the same forward edges and do not scan unrelated project assets.

## Path syntax

Supported key paths:

- `$RowName`
- `ItemId`
- `Reward.ItemId`
- `Rewards[0].ItemId`
- `Rewards[].ItemId` on a source key only

One source wildcard is allowed per relationship. Target wildcards, multiple source wildcards, maps, sets, object traversal, and whole-array keys are rejected. Supported key leaves are `FName`, `FString`, booleans, signed/unsigned integers, enums, and soft object/class references.

`bRequired` controls null source keys only. A non-null key that has no target is always an error. `NullLiterals` are interpreted using the key leaf type.

The plugin loads only the tables explicitly referenced by the selected profile. It has no Runtime module, no cooked content, no project module dependency, and it does not replace the stock Data Table editor.

Automation tests use the `DataTableRelationshipInspector` prefix.
