# GenericEditorTools

GenericEditorTools is a small set of standalone Unreal Engine Editor plugins. The plugins were separated from the Sonheim project and build without Sonheim, Client, or GTTool runtime modules.

The repository contains four independent editor plugins:

- `GCViewer` — capture and compare editor UObject snapshots and references.
- `DataTableRelationshipInspector` — inspect and validate explicitly declared DataTable relationships.
- `WidgetLayoutPreview` — compose standard `UUserWidget` blueprints in an editor-only preview canvas.
- `BindWidgetVisualizer` — inspect BindWidget contracts and ordinary name-based widget lookup patterns. The plugin descriptor is `GenericBindWidgetVisualizer.uplugin`.

## Engine and project support

The current validation uses Unreal Engine 5.5.x. All four plugins contain Editor-only modules; they do not add runtime modules or cooked content. Install only the plugins needed by a project.

## Install into a project

Place this repository below the project's `Plugins` directory:

```text
<Project>/Plugins/GenericEditorTools/
├─ GCViewer/
├─ DataTableRelationshipInspector/
├─ WidgetLayoutPreview/
└─ BindWidgetVisualizer/
```

Enable the desired plugins from the Unreal Editor Plugins window or in the project's `.uproject` file, regenerate project files, and build the project's Editor target with the project's configured Unreal Engine.

## Project-specific assets

Project Data Assets are not committed to this repository. Create them in each consuming project when needed:

- `WidgetLayoutPreview`: create a `UWidgetLayoutPreviewProfile` to persist widget entries and layout. If no profile exists, the editor tab can discover Widget Blueprints under `/Game` into a transient profile.
- `DataTableRelationshipInspector`: create a `UDataTableRelationshipProfile` and declare that project's DataTables and key paths explicitly.

Keep the profile assets in the consuming project because their soft references and reflected paths are project-specific.

## Source build and package build

Use the Unreal Engine selected by the consuming project for source builds. To create a distributable editor plugin package, run Unreal AutomationTool's `BuildPlugin` command against the desired `.uplugin` and write the result to a local output directory. Keep `Binaries`, `Intermediate`, `Saved`, `PluginBuilds`, and ZIP archives out of the source repository; attach versioned packages to a release instead.

## Validation

See [VALIDATION.md](VALIDATION.md) for the validation scope and [FEATURE_PORTING_MATRIX.md](FEATURE_PORTING_MATRIX.md) for the project-coupling and portability decisions made during extraction.
