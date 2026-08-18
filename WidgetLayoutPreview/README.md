# Widget Layout Preview

An Editor-only Unreal Engine 5.5 plugin for composing several standard `UUserWidget` Widget Blueprints on one preview canvas.

Create a **Widget Layout Preview Profile** Data Asset, add Widget Blueprint entries, and open **Window > Widget Layout Preview**. Each entry owns its preview-only anchors, offsets, alignment, auto-size flag, visibility, and Z-order. Editing the profile never modifies a Widget Blueprint CDO.

The tab restores the last selected project profile. If no selection was saved, it prefers `DA_<ProjectName>WidgetLayoutPreview`, then the first project profile in deterministic path order. If the project has no profile asset yet, the tab builds a transient list from the Widget Blueprints under `/Game`; the status line identifies this list as auto-discovered and unsaved. Only checked entries and the currently selected entry are instantiated in the preview world.

The workspace keeps the original two-pane workflow: an entry list with name/path/category search, category and favorites filtering, an independent fragment visibility filter, visibility checks, fragment markers, clear-all and refresh actions; plus a scrollable selected-entry editor with changed-field highlighting, per-field reset, whole-entry reset, apply/save, path display, and Widget Blueprint opening. Clearing checks still leaves the selected widget visible for inspection. Anchors, position, alignment, size, auto-size, and Z-order remain editable alongside full profile details and the composed preview. Animation controls use separate play/pause/stop buttons and include loop, scrub, and speed controls. Standard resolution presets including 1600×900, custom resolution, project DPI scaling, fit view, 10–200% scrollable zoom, and a profile-configured safe-zone overlay are available. Every edit targets the profile asset only.

The preview uses Unreal's design-time widget creation path in a dedicated Editor preview world. `PreConstruct` execution is off by default. Preview widgets must still keep `RebuildWidget` and `SynchronizeProperties` design-time safe and must not assume that a player, GameInstance, gameplay subsystem, or project manager exists. Enable `PreConstruct` only for profiles whose widgets follow the same rule.

Preview content is hit-test invisible, so buttons, text inputs, and other controls cannot invoke project interaction code or take focus. The tool discovers standard `UWidgetAnimation` properties and evaluates them through a dedicated sequence player. It does not call `UUserWidget::PlayAnimation`, so widget animation-start callbacks are not broadcast by the preview controls. Zero-duration animations cannot be played.

## Known limitation

The preview evaluates the ordinary Widget Animation timeline directly. `UMovieSceneTimeWarpTrack` playback remapping is not reproduced, so animations that contain a Time Warp track can show a different playback rate or pose than runtime. Client-specific animation-name presets and layout-assist policies are not inferred.

This plugin has one Editor module, no Runtime module, no cooked content, no project module dependency, no hard-coded content paths, and no project-specific widget base class or layer enum.

Automation tests use the `WidgetLayoutPreview` prefix.

For use in another project, copy the output produced by Unreal's `BuildPlugin` command rather than copying `Binaries` or `Intermediate` from a working project checkout.
