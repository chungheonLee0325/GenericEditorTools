# Generic Editor Tools — Feature Porting Matrix

This matrix records the porting boundary from the original Client plugins. The target is feature preservation without Client, TS, GTTool, or content-path coupling; it is not a pixel-identical copy of project-specific screens.

## GC Viewer

### Preserved

- The original `SGCViewer` UI is byte-identical to the Client source at the time of extraction.
- PIE snapshot capture and baseline/current comparison.
- Added, removed, and existing object filters and class filtering.
- Auto-compare interval and progress.
- Single-object GC reference-chain inspection and copy text.
- Batch reference analysis, direct-retainer grouping, actionable project boundaries, statistics, and CSV output.

### Generalized

- Project ownership is determined from standard Unreal project/module/package information rather than a named game module.
- Snapshot output uses `ProjectSavedDir()/GCViewer`.

### Excluded

- None of the original production UI was removed. Test fixtures remain under `Private/Tests` because they validate strong/weak and nested-container GC paths; they are not runtime or project data.

## BindWidget Visualizer

### Preserved or rebuilt generically

- Widget hierarchy, `BindWidget`, `BindWidgetOptional`, `BindWidgetAnim`, missing and type-mismatch states.
- `BIND`, `VIS`, `TEXT`, and `DEV` work modes.
- Search with previous/next navigation, auto refresh, Used By, and per-project settings.
- Configurable widget-class/badge columns, independent Blueprint/visibility/text/structure badge groups, and optional native parent-class source scanning.
- Binding, normal, issue, optional, literal-name lookup, animation, inherited, visibility-state, and visibility-control filters.
- C++ member-use locations, Blueprint variable use, and visibility control from C++, Blueprint, and Widget Animation property tracks.
- Effective parent visibility, slot class, container status, inherited widget origin, and ListView entry class.
- Two-way selection sync between the tree and the Widget Blueprint Designer.
- Selection details, C++ and Blueprint variable-node navigation, double-click source opening, row context actions, declaration/forward/null-check generation, checked-name copy, and clipboard buffer.
- Standard `GetWidgetFromName(...)` and `WidgetTree->FindWidget(...)` with literal `TEXT`, inline `FName`, and unambiguous same-file const `FName` aliases.
- Stock `TextBlock`/`RichTextBlock` audit and C++/Blueprint `SetText` control.

### Intentionally excluded

- `GETOBJ`, `GET_OBJ`, `CreateUI`, GTTool integration, TS widget classes, TS slot naming, and parent-project wrapper rules.
- `GTLOC`, TS `LocalInfo`, localization table mutation, and other Client localization DTOs. The generic `TEXT` mode uses standard `FText` identity only.
- Project-specific code-evidence roots and hard-coded content directories.

## Widget Layout Preview

### Preserved or rebuilt generically

- Multiple Widget Blueprints composed in one design-time canvas.
- Entry search, categories, favorites, visible checks, fragment markers/filtering, and clear-all.
- Anchors, position, alignment, size, auto-size, Z-order, per-entry reset, Apply/save, and modified markers.
- Resolution presets, custom resolution, project DPI, fit view, scrollable zoom, background color, and safe-zone overlay.
- Selected-entry highlight without modifying the Widget Blueprint.
- Standard Widget Animation discovery, play/pause/stop/loop/scrub/speed, callback suppression, dynamic-binding suppression, and pre-animated-state restore.
- Dedicated preview world, opt-in `PreConstruct`, and hit-test-invisible preview content.

### Intentionally excluded

- `DA_UMGPathInfo`, TS widget base classes, Client layer/Z-order enums, Client safe-zone rules, TS ScaleBox policy, and writes to Widget Blueprint CDOs.
- Name-based Client presets such as `Ani_Auto_Open`, `Ani_Auto_Loop`, Auto Flow, nested-cue policy, and Client layout assist.
- `UMovieSceneTimeWarpTrack` remapping remains a documented generic limitation.

## Data Table Relationship Inspector

### Preserved or rebuilt generically

- Project-wide DataTable browsing without a profile and profile-only filtering when desired.
- Table search, aliases, favorites, history, mouse/keyboard navigation, read-only grid, sorting, column filter, search-column filter, width handling, cell detail/copy, CSV, and import-source opening.
- Forward and reverse overlays, unresolved-only filtering, candidate navigation, stock DataTable row opening, diagnostics, and relationship-draft copy.
- Explicit relationship Data Assets with soft table references, typed scalar/composite keys, `$RowName`, nested struct/fixed-index/source-array paths, null sentinels, cardinality checks, reverse indexes, and Data Validation.

### Intentionally excluded

- `/Game/TSL/Table`, `Source/Client`, language/namespace tables, reward policy, source-code evidence, Excel naming conventions, and built-in table-name inference.
- Maps, sets, object traversal, target wildcards, multiple source wildcards, and time-warp-like conditional key expressions are currently rejected explicitly instead of guessed.

## Portability boundary

- All four plugins contain Editor modules only and no cooked content.
- Production sources depend only on Unreal Engine Editor/runtime modules.
- Profile assets are Editor-only and hold soft asset references.
- The plugins are validated together in an empty host project, not only inside Sonheim.
