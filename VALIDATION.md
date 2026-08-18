# Generic Editor Tools — Validation

Latest package validation: 2026-08-18

Engine: Unreal Engine 5.5.x

## BuildPlugin package smoke

The standalone checkout was built with Unreal Automation Tool `BuildPlugin`. The package output used a short local directory so that generated paths stayed below the Windows path-length limit.

All four plugins completed compilation and packaging:

- GCViewer: success
- GenericBindWidgetVisualizer: success
- WidgetLayoutPreview: success
- DataTableRelationshipInspector: success (two Editor modules)

The package directories are temporary validation outputs and are not part of this repository.

## Empty-project automation

The most recent complete empty-project automation run was performed on 2026-08-13. The packaged plugins were mounted together in a content-empty host project and tested with `UnrealEditor-Cmd.exe`, `-unattended`, and `-nullrhi`.

| Suite | Succeeded | Failed | Not run |
|---|---:|---:|---:|
| GCViewer | 13 | 0 | 0 |
| BindWidgetVisualizer | 10 | 0 | 0 |
| WidgetLayoutPreview | 7 | 0 | 0 |
| DataTableRelationshipInspector | 10 | 0 | 0 |
| Total | 40 | 0 | 0 |

The detailed commandlet reports were kept in the local validation workspace and are not committed here.

## Package integrity

- The 2026-08-18 package descriptors use `Installed=true`, `EngineVersion=5.5.0`, `CanContainContent=false`, and Editor-only modules.
- All four standalone source trees compile with the configured Unreal Engine, and each package contains the expected plugin descriptor and compiled Editor module(s).
- Generated package output is kept outside the repository; no `Binaries`, `Intermediate`, `Saved`, or ZIP files are tracked here.
- Production-source scans found no Client/Sonheim/GTTool/GETOBJ/CreateUI/GTLOC/TS-class/content-root/drive-path coupling. Negative-test fixtures may contain legacy token strings by design.

## Remaining manual check

Perform one interactive smoke check in a fresh consuming project before treating the visual arrangement as approved. In particular, open the BindWidgetVisualizer, DataTableRelationshipInspector, and WidgetLayoutPreview tabs, then verify selection, profile loading, and the main navigation paths. A successful `BuildPlugin` run does not replace this editor-session check.
