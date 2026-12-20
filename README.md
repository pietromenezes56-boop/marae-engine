# Marae Engine

Marae Engine is a Windows game engine project with an integrated editor, 2D and 3D workflows, C# and Liodas scripting, scene tools, audio, physics, lighting, and asset management.

This repository contains only the engine source code and its build dependencies: no editor executables, no scripting binaries, no IDE state, and no user projects. Build it locally (see below) to run it, so a fresh clone starts clean on any machine and carries nothing from the machine it was cloned on. The project remains under active development; expect incomplete features and compatibility changes.

## Build on Windows

1. Install the Microsoft Visual C++ x64 Redistributable.
2. Install the .NET 8 runtime to execute C# scripts. Install the .NET 8 SDK to compile or edit scripts.
3. To build from source, install Visual Studio with the C++ desktop workload and the MSVC toolset selected by MaraeEngine.vcxproj.
4. Open MaraeEngine.slnx or build MaraeEngine.vcxproj for x64, then build `MaraeEngine.Scripting/MaraeEngine.Scripting.csproj`; its outputs belong in the repository's `ScriptRuntime/` directory.

The solution is currently configured for the v145 MSVC toolset. If that toolset is unavailable, install it or change the project to a toolset available on your machine.

The editor uses the bundled third-party dependencies under ThirdParty/. Their licenses and notices are listed in THIRD_PARTY_NOTICES.md.

## Project data

User projects, scenes, settings, generated scripts, and build output are intentionally not part of this repository. Create a fresh project from the editor after building it.

Editor state is stored outside the engine folder, in `Documents/MaraeEngine`: `projects.json` holds the project list and `editor_settings.cfg` holds the global editor settings. That is why deleting or re-cloning the engine never deletes your projects. When the project list is empty at startup, the Project Hub looks for the `Project.marae` marker under `Documents/MaraeEngine/Projects` and re-registers whatever it finds, so projects survive a reinstall. On a machine that never used Marae that folder does not exist, nothing is found, and the Hub opens empty.

## Scripting

Marae supports C# scripts through the .NET runtime and Liodas scripts through its embedded interpreter. The [C# API guide](Docs/Scripting/API.md) covers the typed SDK. The [Liodas guide](Docs/Scripting/LIODAS.md) explains its syntax, lifecycle, native Engine API, examples, and current runtime limits; the same guide is available from the Liodas Script Editor toolbar.

## Rendering status

OpenGL is the established renderer. Vulkan support is experimental and may fall back to OpenGL based on the detected GPU and driver. Locally built editor binaries are not a signed installer and are not a claim of full Vulkan parity.

## Local AI integration (MCP)

The source includes an opt-in local MCP server for AI clients. It runs over `stdio`, stays scoped to one project folder, and provides tools for inspecting scenes/assets and editing scene entities and C# scripts. It does not expose a shell, network access, or arbitrary filesystem access. See the [MCP setup](Docs/MCP.md) and the [complete MCP tools tutorial](Docs/MCP_TOOL_TUTORIAL.md). Scene edits are written to disk with backups; close the project in the editor before requesting MCP writes.

## Engine overview

Marae is a Windows-first, C++ game-engine project with 2D and 3D editor workflows, C# and Liodas scripting, scene and hierarchy editing, physics, lighting, materials, animation, UI, audio, and local asset management. The project is under active development, and feature completeness varies by subsystem. OpenGL is the established renderer; Vulkan remains experimental and may fall back according to hardware and driver compatibility.

## Source license and brand

New source distributions are available under the custom personal-use license in LICENSE. You may modify the code for personal, non-commercial use and share source copies publicly at no charge. Derivatives must use a distinct identity and may not use Marae Engine branding or imply association. Games made with an official, unmodified release may be published and sold, subject to third-party licenses. Earlier copies distributed under MIT remain under their original MIT grant. Third-party components retain their own licenses; see THIRD_PARTY_NOTICES.md. This is source-available under a custom license, not an OSI-approved open-source license.

Project website: [Marae Engine](https://pietromenezes56-boop.github.io/marae-engine/)
