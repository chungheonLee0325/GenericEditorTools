# GC Viewer

GC Viewer is an Editor-only Unreal Engine plugin for capturing PIE UObject snapshots, comparing object counts, and inspecting GC reference chains.

## Requirements

- Unreal Engine 5.5
- An Editor target
- PIE for runtime object snapshot capture

The plugin has no dependency on a game project module and contains no cooked runtime code or content.

## Installation

Copy this directory into `<Project>/Plugins/GCViewer`, regenerate project files if needed, and build the project's Editor target.

## Validation

Automation tests are registered under the `GCViewer` prefix when development automation tests are enabled.
