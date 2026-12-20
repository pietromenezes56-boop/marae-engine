# Marae Engine: User-Centred Product Ideas

## Purpose

This document collects practical improvements that would make Marae Engine
easier to learn, safer to use, and more dependable across a wide range of PCs.
These are proposals, not claims that the features already exist or commitments
to ship them. Each idea starts from a user problem and includes a way to tell
whether the change helped.

## Product principles

- Make the next useful action clear when a user gets stuck.
- Keep the editor responsive and show what long operations are doing.
- Preserve project data when an operation fails or the app closes unexpectedly.
- Let users choose visual quality with clear, honest hardware trade-offs.
- Keep advanced controls available while giving new users a simple first path.
- Do not silently change a project's saved settings or upload project content.

## Priority 0: Trust, recovery, and technical help

### 1. Project Health Check

**User problem:** A project may open with missing assets, invalid scripts, an
unsupported graphics path, or settings that cause very slow loading, but the
reason is hard to identify.

**Idea:** Add a preflight report before opening and before Play. Group findings
into blockers, warnings, and suggestions. Each finding should name the exact
file or setting, explain its effect in plain language, and offer a safe action
such as locate, reimport, compile, or open the relevant setting.

**Success check:** A user can fix a missing texture or script compile error
from the report without searching unrelated panels or guessing what failed.

### 2. Safe startup and recovery mode

**User problem:** A graphics driver or a project-specific setting can prevent
the editor from opening, leaving the user unsure how to recover.

**Idea:** Add a startup recovery choice that opens the Project Hub with the
renderer in a conservative mode, skips loading optional effects, and offers to
open the last project with temporary safe settings. Keep the project's saved
settings intact until the user chooses to save new ones. Include a one-click
open-log action.

**Success check:** The user can reach project files and diagnostics after a
failed normal startup, and can restore the original graphics settings.

### 3. Direct bug reporting to the developer

**User problem:** Reporting a bug takes several rounds of asking for logs,
versions, screenshots, and reproduction steps.

**Idea:** Add a report wizard that sends to Marae's clearly identified
developer-owned support channel, rather than posting to a public forum by
default. Ask what the user was doing, the steps to reproduce it, what they
expected, what actually happened, and whether it happens consistently. Attach
the Marae version, OS, graphics device/driver, active renderer, and relevant
error logs automatically. Let users include a screenshot from the Marae window
and optional project context. Show the exact message, recipient, metadata, and
attachments before the user presses Send. Offer a local support bundle when
offline.

Before sending, compare the report's error signature and summary with known
issues and the user's recent reports. Suggest a likely match or offer to add
new evidence to an existing report. Never silently suppress a report: let the
user continue when the issue is different, has returned after a fix, or needs
to be reported again.

**Success check:** The developer receives a concise report with usable
reproduction steps and technical context, while the user knows exactly what
was sent and to whom.

### Security checks for support reports

**Idea:** Capture only when the user starts a report, default to the Marae
window rather than the whole desktop, and show every image in a review screen.
Run local checks for API keys, tokens, personal information, and clearly
prohibited imagery. Redact or crop sensitive text; block a flagged image until
it is cropped or replaced. Do not upload screenshots to an external classifier.
Never attach project assets, source files, or API credentials automatically.
Let the user remove every optional attachment and edit the report text.

**Success check:** A user can report a visual bug with a relevant screenshot
without accidentally sending unrelated desktop content, credentials, or an
image that should not be shared.

### 4. Error messages that lead to a fix

**User problem:** Compiler, import, physics, and export errors often expose
technical text without explaining what the user should do next.

**Idea:** Keep the complete technical output selectable and copyable, then add
a short plain-language summary, the affected object or file, and a suggested
next action. Link the message to the relevant Inspector field or documentation
topic when possible. Never replace the original error details.

**Success check:** A beginner can resolve common errors such as duplicate
script classes, unsupported drag-and-drop types, or missing export files with
one clear explanation.

## Security by default

Security should protect the user's work without hiding what the engine is
doing. These protections should be visible, reversible where appropriate, and
strict around credentials and untrusted content.

### Safe project and asset handling

- Preview archive contents before extraction and reject paths that escape the
  chosen project directory, unsafe links, and unreasonable expanded sizes.
- Do not execute scripts or plugin code merely because a project or asset was
  opened or imported. State what will run and give the user a clear control.
- Keep project operations scoped to the selected project. Show the destination
  before copying, deleting, or replacing files.
- Warn before opening a project from an unknown source, with a short explanation
  of what scripts and plugins in that project may do.

### Safer AI, MCP, and credential use

- Keep AI and MCP access limited to the selected project and the tools the user
  enabled. Ask before destructive edits, exports, or operations outside that
  project boundary.
- Store API keys in the OS credential store when available; never include them
  in logs, support reports, screenshots, or generated examples.
- Show a readable history of external actions and let the user review or undo
  supported changes.
- Make network use explicit. A locally running MCP server should not gain
  internet or unrelated file access as a side effect of connecting it.

### Trusted updates and packages

Verify downloaded updates and runtimes with published checksums or signatures
before installation. Explain a failed verification in plain language and leave
the current working installation available for recovery.

**Success check:** Importing a project, connecting an assistant, or updating
Marae cannot silently grant access to unrelated files, run untrusted code, or
expose saved credentials.

## Priority 1: A smoother everyday workflow

### 5. First-project guided path

**User problem:** A blank scene does not show what to create first, where
scripts belong, or how an object becomes playable.

**Idea:** Offer an optional short setup path: create a project, add a camera,
make a floor, add a controllable object, attach a script, press Play, and
troubleshoot a failed Play. Provide a ready-to-edit example project and a
separate empty-project option. The guide should use the actual current Marae
API and controls.

**Success check:** A new user can create and run a small scene without needing
to copy a script into an undocumented folder or rename classes by guesswork.

### 6. Searchable command palette

**User problem:** Users have to remember which menu or panel contains an action.

**Idea:** Add a keyboard-first search for commands, settings, panels, objects,
and help topics. Show shortcuts and a short description beside each result.
Keep results context-aware, such as showing UI actions while editing UI and
scene actions while editing a scene.

**Success check:** A user can find common actions such as import, focus,
duplicate, compile, open Profiler, and change the active graphics backend by
typing part of the name.

### 7. Consistent contextual help

**User problem:** Similar controls use different names or explanations, and
users cannot tell whether a setting affects the editor, the game, or both.

**Idea:** Use one help pattern across the Inspector, Global Light, sound,
physics, import settings, and export. Each help entry should state what the
control changes, when it applies, its performance cost, and a practical example.
Label editor-only and Play-only settings explicitly.

**Success check:** The same term has the same meaning throughout the UI, and a
user can predict the effect of a setting before changing it.

### 8. Predictable selection and multi-edit

**User problem:** It is easy to select an object behind a panel, accidentally
move a locked object, or change only one member of a multi-selection.

**Idea:** Give panels clear input priority, expose selection-lock state in the
Hierarchy, and show mixed values for every multi-editable Inspector property.
When values differ, present a neutral mixed-state marker; editing it should
apply the chosen value to all selected objects. Show how many objects will be
affected before a destructive action.

**Success check:** A user can move, lock, delete, or edit a group without
unexpected viewport selection or hidden per-object differences.

### 9. Asset import that explains the result

**User problem:** Users do not know where an imported file went, which data was
read, or why an image/model/audio file could not be used.

**Idea:** Show a preview and detected details before or after import: format,
dimensions, mesh count, materials, animation clips, audio duration, and any
unsupported data. Provide a clear destination, cancellable progress, and a
direct action to open or use the imported asset. Explain which formats are
supported by the current build.

**Success check:** After importing a texture, model, or sound, the user can
locate it and understand any missing animation, material, or format support.

### 10. Better snapping and alignment feedback

**User problem:** Building structures is slow when docking only works from some
directions or the user cannot tell what will snap before releasing the mouse.

**Idea:** Preview face, edge, and vertex alignment before the drop. Show the
target face and proposed transform, keep the dragged object's rotation stable
unless the user explicitly chooses rotation alignment, and display why a snap
was rejected. Add numerical alignment commands for matching X, Y, or Z values.

**Success check:** Repeating a wall, floor, or frame placement produces the
same result from either side and does not rotate objects unexpectedly.

### 11. Undo and recovery users can trust

**User problem:** Users hesitate to try tools when they are unsure whether an
operation can be undone or whether a crash will lose recent work.

**Idea:** Make undo/redo coverage visible for scene edits, hierarchy changes,
material changes, and asset operations. Add a recent-actions list with clear
labels. Show the last successful save and offer recovery snapshots after an
unexpected close.

**Success check:** A user can identify which operations are reversible and
restore recent scene edits after an interrupted session.

## Priority 1: One editor that fits weak and strong computers

### 12. Honest graphics profiles for low-end and high-end PCs

**User problem:** A preset label may not match the settings actually used, or
the editor may become unstable when a high-quality option exceeds the machine.

**Idea:** Keep quality profiles understandable and ordered from lowest cost to
highest visual quality. Display the effective settings, estimated VRAM use,
expected frame-rate range when available, and any compatibility fallback. On
low-end machines, favour stable frame pacing, responsive editing, and graceful
reduction of expensive effects. On high-end machines, expose higher shadow,
reflection, and post-processing budgets without silently lowering quality.
Always let the user inspect and override the recommendation.

**Success check:** The selected profile and the effective renderer settings
agree, and the user knows why the editor chose or changed a setting.

### 13. Separate editor responsiveness from game quality

**User problem:** A heavy test scene can make the editor hard to use even when
the user only needs to edit hierarchy, scripts, or materials.

**Idea:** Add an editor preview budget independent from the project's Play and
export quality. Offer viewport resolution scaling, paused thumbnail updates,
reduced background refresh, and a fast editing mode. Make the active preview
budget visible and restore the user's prior setting when leaving it.

**Success check:** A user can work in a large scene on a weak computer without
changing the quality configuration that will be used by the game.

### 14. Profile memory and CPU by actual workload

**User problem:** A single CPU or RAM number does not tell users which scene,
object, script, texture, or effect is responsible for a slowdown.

**Idea:** Show measured frame time by major subsystem and practical scene
contributors: visible mesh count, texture memory estimate, active lights,
shadow casters, physics bodies, audio voices, and script time. Mark estimates as
estimates and measured values as measured. Suggest reversible actions, such as
reducing texture dimensions or limiting shadow casters, without silently
changing project data.

**Success check:** Users can identify a likely source of a performance problem
and compare the effect of a change on the same scene.

## Priority 2: Help for learning and advanced work

### 15. Documentation tied to the installed version

**User problem:** Online examples can target an older API and lead to
unavailable methods or confusing compiler errors.

**Idea:** Ship versioned C# and Liodas references with the editor. Generate API
lists from the functions actually registered by the runtime. Include short
working examples, where to attach each script, expected scene setup, and
known limitations. Add search, copy, and links from compiler diagnostics.

**Success check:** An example copied from the installed guide compiles against
that installed build, or clearly states its required version and setup.

### 16. Reproduction projects for common systems

**User problem:** It is difficult to learn physics, animation, lighting, UI,
and scripting from isolated code fragments.

**Idea:** Provide small complete examples with scenes, assets, and scripts for
movement, jumping, vehicle controls, UI buttons, animation state changes,
lights/shadows, and audio. Each example should say what can be changed safely
and how to reset it.

**Success check:** Users can open an example, press Play, and see the described
behaviour without manually assembling undocumented components.

### 17. Accessibility and comfortable UI scaling

**User problem:** Small text, icon-only actions, or low contrast make long
editing sessions tiring and exclude users with different visual needs.

**Idea:** Support editor-wide text/UI scaling, clear focus indicators, keyboard
navigation, high-contrast theme options, and text labels for important icons.
Keep the layout usable at laptop resolutions and after Windows display scaling.

**Success check:** Core tasks remain usable at 125%, 150%, and 200% display
scaling without clipped buttons or inaccessible panels.

### 18. Project portability check

**User problem:** A project can work on its creator's machine but fail on
another computer because of absolute paths, missing dependencies, or ignored
files.

**Idea:** Add a portability report that finds absolute file references,
missing assets, case-sensitive path mismatches, required runtimes, and files
outside the project root. Provide a clean copy or package preview before export.

**Success check:** A user can move a project to another supported computer and
see missing requirements before opening or exporting it.

## Suggested order

1. Safe startup, private-by-default bug reports, and project/credential safety.
2. Project Health Check, actionable errors, and reliable recovery.
3. Honest hardware profiles and editor responsiveness controls.
4. Guided first project, contextual help, and version-matched scripting docs.
5. Predictable hierarchy/multi-edit, import feedback, and snapping previews.
6. Performance explanations, portability checks, complete examples, and
   accessibility refinements.

## How to choose the next idea

Prioritize an idea when it prevents data loss, blocks a common task, causes
repeated user confusion, or makes the editor unusable on a supported PC. Before
shipping it, define a reproducible user task, test it on at least one low-end
and one high-end configuration when available, and verify the failure path as
well as the happy path. Keep feature requests separate from implementation
claims until the feature is built and checked.
