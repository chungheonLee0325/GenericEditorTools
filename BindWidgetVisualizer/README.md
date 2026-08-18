# BindWidget Visualizer

An Editor-only Unreal Engine 5.5 plugin for inspecting standard UMG widget contracts.

The plugin adds a **BindWidget Visualizer** tab to the Widget Blueprint Editor. It shows:

- the designer widget hierarchy;
- required and optional `BindWidget` properties;
- missing bindings and property/widget type mismatches;
- C++ member access to bound widgets;
- standard `GetWidgetFromName(...)` and `WidgetTree->FindWidget(...)` references, including source file and line number.
- standard `BindWidgetAnim`/Widget Animation entries;
- `BIND`, `VIS`, `TEXT`, and `DEV` work modes with persisted filters and settings;
- a configurable badge column with independent Blueprint-usage, visibility-control, text-control, and structure badge groups;
- optional native parent-class source scanning for inherited C++ widget references;
- widget visibility state, inherited parent effects, and C++/Blueprint/animation visibility control;
- standard `TextBlock`/`RichTextBlock` audit for empty text, localized namespace/key identity, culture-invariant or unkeyed text, and C++/Blueprint `SetText` control;
- direct editing of standard `FText` source, namespace/key identity, and culture-invariant state from the detail panel;
- inherited-widget, panel-slot, and ListView entry-widget information;
- Used By asset packages, auto refresh, previous/next search navigation, and selected source details;
- two-way selection sync between the visualizer and the Widget Blueprint Designer;
- row context actions for name copy, export selection, one or more C++ usage locations, and Blueprint variable-node navigation;
- generated standard UE property declarations, forward declarations, required-widget null checks, and checked-name copy.
- `Uses:` rows only for bound containers that receive a dynamically created, statically identifiable widget through standard `AddChild*` or `SetContent` calls.

The name lookup scanner recognizes literal `TEXT("Name")`, inline `FName(TEXT("Name"))` or `FName("Name")`, and same-file `const FName` aliases initialized from a literal. An enclosing standard `Cast<T>` or `CastChecked<T>` supplies the expected widget type for `GetWidgetFromName`. Dynamic expressions are deliberately not guessed.

Dynamic child usage recognizes direct `CreateWidget<T>`, `WidgetTree->ConstructWidget<T>`, and `NewObject<T>` expressions, plus variables whose widget type can be established from a declaration or one of those constructors. Designer parent-slot ownership is not reported as `Uses:`.

This plugin has no game-module dependency, no runtime module, no cooked content, and no project-specific lookup macros. The descriptor/module identifier is `GenericBindWidgetVisualizer`, so it can coexist with a legacy plugin whose module is named `BindWidgetVisualizer`. Install it under a project's `Plugins` directory, enable `GenericBindWidgetVisualizer`, and build the project's Editor target.

`GETOBJ`, `GET_OBJ`, `CreateUI`, GTTool, TS widget subclasses, `GTLOC`, and project-specific localization DTOs are intentionally not supported. The `TEXT` mode is based only on stock Unreal `FText`, `TextBlock`, `RichTextBlock`, and `SetText` behavior.

Automation tests use the `GenericEditorTools.BindWidgetVisualizer` prefix.
