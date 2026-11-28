# Scripting Compatibility

## Policy

- The current public API is `MaraeApi 1.0`.
- Compatible additions increment the minor version and preserve 1.x scripts.
- Changes to signatures, behavior, or lifecycle require a new major version, an editor notice, and a migration guide.
- Runtime exception isolation must be preserved: a failing script must not crash the editor or other scripts.
- Asset, animation, and entity IDs are identifiers, not mutable display text.

## Safe migration

1. Compile the project with the diagnostics button before changing versions.
2. Fix API errors using the examples under `Docs/Scripting/Examples`.
3. Do not define a class with the same name in two script folders; all active project files are compiled together by Roslyn.
4. When renaming a script, keep the type name attached to the component or attach the new type through the Inspector.

## Current scope

The SDK provides facades for input, time, transforms, physics, collisions, audio, lights, materials, UI, animation, events, and navigation. Arbitrary scene loading, line-by-line debugging, and expression evaluation are not part of API 1.0.
