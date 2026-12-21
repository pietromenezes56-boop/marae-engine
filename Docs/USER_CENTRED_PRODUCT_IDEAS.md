# Marae Engine: Remaining User-Centred Improvements

## Purpose

This file contains proposals that are still incomplete. Implemented features
have been removed from the list. Where a feature exists in a basic form, only
its unimplemented improvements remain below. These are proposals, not claims
that the listed work is already available.

## Trust, recovery, and support

### Safer startup recovery

Offer a startup recovery choice that opens the Project Hub in a conservative
graphics mode, skips optional effects, and opens the last project with temporary
safe settings. Preserve the project's saved settings unless the user chooses
to save new ones. Include a one-click action to open the relevant log.

**Success check:** A user can reach project files and diagnostics after a
failed normal startup and restore the original graphics settings.

### Safer bug reports and support bundles

Before preparing a report, compare its error signature and summary with known
issues and recent reports. Suggest a likely match, but never suppress a report:
let the user continue when the problem differs, returned after a fix, or needs
new evidence. Add an offline support bundle that the user can inspect before
sending.

For screenshots, capture only after the user starts a report, default to the
Marae window, and show each image in a review screen. Check locally for API
keys, tokens, and personal information; allow cropping or replacing flagged
images. Do not upload images to an external classifier. Never attach project
assets, source files, or credentials automatically.

**Success check:** Users can review exactly what they are preparing to send and
avoid accidentally sharing unrelated desktop content or credentials.

### Actionable error explanations

Keep the complete technical output selectable and copyable, then add a short
plain-language explanation, the affected object or file, and a suggested next
action. Link the message to the relevant Inspector field or documentation topic
when possible. Do not replace the original error details.

**Success check:** A beginner can resolve common compiler, import, physics, and
export errors without guessing what to do next.

## Security by default

### Safe project and asset handling

- Preview archive contents before extraction; reject paths that escape the
  selected project, unsafe links, and unreasonable expanded sizes.
- Do not execute scripts or plugin code merely because a project or asset was
  opened or imported. State what will run and provide a clear control.
- Show the destination before copying, deleting, or replacing project files.
- Warn before opening a project from an unknown source and explain that its
  scripts or plugins may run when the user starts the game or enables them.

### Safer AI, MCP, and credentials

- Limit AI and MCP access to the selected project and enabled tools. Ask before
  destructive changes, exports, or operations outside that project.
- Store API keys in the OS credential store when available. Exclude them from
  logs, reports, screenshots, and generated examples.
- Show a readable history of external actions and support undo for actions that
  can safely be reversed.
- Make network use explicit. A local MCP connection must not grant internet or
  unrelated file access as a side effect.

### Trusted updates and packages

Verify downloaded updates and runtimes with published checksums or signatures
before installation. Explain verification failures and keep the current
working installation available for recovery.

**Success check:** Opening projects, connecting assistants, and installing
updates cannot silently run untrusted code or expose saved credentials.

## Workflow improvements

### Project templates and complete examples

Offer a ready-to-edit starter project and a separate empty-project option.
Provide small runnable examples for movement, jumping, vehicle controls, UI,
animation states, lights and shadows, and audio. Each example should include
its scene, assets, and scripts, explain what can be changed safely, and provide
a reset path.

**Success check:** A user can open an example, press Play, see the described
behaviour, and return to the original example state.

### Context-aware command search

Extend command search to include settings, panels, objects, and help topics.
Show shortcuts and short explanations. Filter results by context, such as UI
actions while editing UI and scene actions while editing a scene.

**Success check:** Users can find actions and help by typing part of their
name, without needing to remember which menu contains them.

### Consistent contextual help

Use the same help pattern across the Inspector, Global Light, sound, physics,
import, and export. Each entry should state what the control changes, when it
applies, its performance cost, and a practical example. Label editor-only and
Play-only settings clearly.

**Success check:** A user can predict a setting's effect before changing it,
and the same term has the same meaning throughout the interface.

### Clear asset-import results

After import, show detected format and relevant details: image dimensions,
model meshes and materials, animation clips, audio duration, and unsupported
data. Make the destination and cancellable progress clear, with an action to
open or use the imported asset. State which formats the current build supports.

**Success check:** A user can locate an imported resource and understand why
some data, such as an animation clip, could not be used.

### More informative snapping feedback

When a snap is rejected, explain why and identify the target face, edge, or
vertex involved. Keep the proposed transform and object rotation visible before
the drop, including in cases where several faces are already aligned.

**Success check:** Users can diagnose a rejected snap without guessing whether
distance, orientation, or another object blocked it.

### Visible undo coverage and recent actions

Show which scene, hierarchy, material, and asset operations support undo. Add a
recent-actions list with clear labels and expose the last successful save.
Preserve recovery snapshots after unexpected closes.

**Success check:** Users can tell which changes are reversible and find their
latest save or recovery point.

## Performance and accessibility

### More informative graphics profiles

Show the effective renderer settings, estimated VRAM use, expected frame-rate
range when available, and any compatibility fallback. Keep the profiles ordered
from lowest cost to highest visual quality. Let users inspect and override the
recommendation; do not silently lower quality without explaining it.

**Success check:** The selected profile agrees with the effective settings and
users can see why the engine selected a fallback.

### Extend the editor preview budget

Build on viewport resolution scaling with paused thumbnail updates, reduced
background refresh, and a fast editing mode. Keep this budget independent from
Play and export quality, show the active preview mode, and restore the prior
setting when leaving it.

**Success check:** Users can keep editing a heavy scene on a weaker computer
without changing the quality used by the game.

### Comfortable and accessible UI

Add clear keyboard focus indicators, complete keyboard navigation, and text
labels for important icon-only actions. Verify that core workflows remain
usable at 125%, 150%, and 200% Windows display scaling, including laptop-sized
windows and docked panels.

**Success check:** Core controls remain visible and reachable at common display
scales and window sizes.

## Portability improvements

Extend the portability report to find required runtimes and dependencies,
files outside the project root, and ignored files that are required to open or
export the project. Add a clean-copy or package preview that shows included and
excluded files before creating anything.

**Success check:** Before moving or exporting a project, users can see missing
requirements and review exactly which files the package will contain.

## How to prioritize

Prioritize work that prevents data loss, blocks a common task, causes repeated
confusion, or makes the editor unusable on a supported computer. Define a
reproducible user task before implementation and check the failure path as well
as the normal path. Keep proposals separate from implementation claims until
the feature is built and verified.
