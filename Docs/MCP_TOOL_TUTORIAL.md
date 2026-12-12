# Marae Engine MCP Tools: Complete Tutorial

This guide explains how to connect an MCP client to Marae's local server and use its tools to inspect or edit a project. The server operates on project files on your computer. It does not open the Marae window, run the game, or synchronize edits into a scene already loaded by the editor.

## 1. Requirements

- A Marae Engine x64 build that includes `--mcp-server`.
- A Marae project whose root contains an `Assets` folder.
- An AI client that supports MCP servers over `stdio`.
- The absolute paths to the executable and project root.

Use the executable you built or received. Pass the project root, not its `Assets` folder.

## 2. Configure your MCP client

Add a server entry to your client's MCP configuration. Clients may use a settings page instead of a JSON file, but the same command and arguments apply:

```json
{
  "mcpServers": {
    "marae-project": {
      "command": "C:/path/to/MaraeEngine.exe",
      "args": ["--mcp-server", "C:/path/to/YourProject"]
    }
  }
}
```

On Windows, use forward slashes or escape backslashes as `\\` in JSON. Create a separate entry for each project. Restart or reload MCP servers in the client after changing the configuration.

The process must remain open while the client uses the server. Protocol messages use `stdin` and `stdout`; diagnostics go to `stderr`. Do not configure the client to launch Marae without the `--mcp-server` argument.

## 3. Recommended first workflow

1. Call `project_info` and confirm the project name and path.
2. Call `list_scenes` to see the available scenes.
3. Call `inspect_scene` on the intended scene before requesting changes.
4. Make one small change at a time with a `scene_*` tool.
5. Call `inspect_scene` again to review the result.
6. Open the project in Marae and verify it visually.

Save and close the project in the editor before changing files. If the editor still has a scene open, a later save can overwrite the MCP changes.

## 4. Available tools

The names below are exact MCP tool names. Arguments not marked required are optional.

### `project_info`

Returns the project name and configured root, whether `Project.marae` exists, and a brief scene list. It takes no arguments. Use it first to confirm the client is connected to the intended project.

### `list_scenes`

Lists `.scene` files under `Assets/Scenes`, including each relative path and name. It takes no arguments.

### `list_assets`

Lists assets under `Assets` or one of its subfolders. Each entry includes a relative path, extension, and size in bytes.

| Argument | Type | Required | Default / description |
|---|---|---:|---|
| `subdirectory` | string | no | `Assets`, for example `Assets/Textures` |
| `limit` | integer | no | `500`; capped at 2,000 entries |

Example: `{"subdirectory":"Assets/Textures","limit":100}`

### `inspect_scene`

Reads the serialized scene structure: names, persistent IDs, parent/child links, primitive, mesh path, components, position, quaternion, scale, and color.

| Argument | Type | Required |
|---|---|---:|
| `scenePath` | string | yes |

The path must be relative to the project root and point to a `.scene` file under `Assets/Scenes`.

```json
{"scenePath":"Assets/Scenes/Main.scene"}
```

For duplicate names, `occurrence` starts at zero and follows serialized hierarchy order. Use `savedId` and `parentSavedId`, when available, to understand the hierarchy.

### `scene_create_entity`

Adds a geometric primitive to the scene and creates a backup of the original scene.

| Argument | Type | Required | Default |
|---|---|---:|---|
| `scenePath` | string | yes | — |
| `name` | string | yes | — |
| `primitive` | string | no | `Cube` |
| `position` | 3-number array | no | `[0,0,0]` |
| `scale` | 3-number array | no | `[1,1,1]` |
| `color` | 3-number array | no | `[1,1,1]` |

Supported primitives: `Cube`, `Sphere`, `Cylinder`, `Cone`, `Capsule`, `Plane`, `Wedge`, `Torus`, `Triangle`, and `Quad`. Names must be unique in the scene, contain no more than 128 characters, and must not start with `@`.

```json
{
  "scenePath":"Assets/Scenes/Main.scene",
  "name":"Platform",
  "primitive":"Cube",
  "position":[0,1,0],
  "scale":[4,0.25,4],
  "color":[0.2,0.7,0.35]
}
```

### `scene_set_transform`

Updates one or more transform values on an existing entity, preserves the rest of the scene, and creates a backup before saving.

| Argument | Type | Required | Description |
|---|---|---:|---|
| `scenePath` | string | yes | Scene under `Assets/Scenes` |
| `name` | string | yes | Exact entity name |
| `occurrence` | integer | no | Zero-based duplicate-name index; default `0` |
| `position` | 3-number array | no | New XYZ position |
| `rotationQuaternion` | 4-number array | no | `[x,y,z,w]`; normalized by the server |
| `scale` | 3-number array | no | New XYZ scale; no axis may be zero |

Provide at least one of `position`, `rotationQuaternion`, or `scale`.

```json
{
  "scenePath":"Assets/Scenes/Main.scene",
  "name":"Platform",
  "occurrence":0,
  "position":[2,1,0],
  "scale":[5,0.25,4]
}
```

The MCP tool accepts and writes quaternions, not Euler angles. If a rotation needs conversion, have the AI calculate and normalize the quaternion, then check the orientation in Marae.

### `scene_delete_entity`

Removes an entity and creates a backup. To prevent orphaned children, the server refuses to delete a parent that still has children.

| Argument | Type | Required |
|---|---|---:|
| `scenePath` | string | yes |
| `name` | string | yes |
| `occurrence` | integer | no; default `0` |

```json
{"scenePath":"Assets/Scenes/Main.scene","name":"Platform","occurrence":0}
```

This permanently removes the selected entity from the scene file. Check the name and occurrence before authorizing the call. Remove children first or reorganize the hierarchy in the editor.

### `read_script`

Reads a C# `.cs` file from `Assets/Scripts` or the legacy `Scripts` folder.

| Argument | Type | Required |
|---|---|---:|
| `path` | string | yes |

Example: `{"path":"Assets/Scripts/CameraWASD.cs"}`

### `create_script`

Creates a script in `Assets/Scripts`. It does not overwrite an existing file.

| Argument | Type | Required | Description |
|---|---|---:|---|
| `path` | string | yes | Relative `.cs` path under `Assets/Scripts` |
| `className` | string | no | C# class name used when `content` is omitted |
| `content` | string | no | Complete C# file; omitted content creates a minimal `ScriptBehaviour` class |

```json
{"path":"Assets/Scripts/RotateObject.cs","className":"RotateObject"}
```

When providing `content`, include the complete file: `using` directives, class declaration, and braces. Creating a file does not compile it or attach it to an entity. Open it in the editor, attach it, then compile the scripts.

### `update_script`

Replaces an existing `.cs` file under `Assets/Scripts`, saving the previous version as `.mcp.bak`.

| Argument | Type | Required |
|---|---|---:|
| `path` | string | yes |
| `content` | string | yes |

The content cannot be empty. After editing, review the script or read it back with `read_script`, compile it in Marae, and fix any compiler errors.

## 5. Read-only MCP resources

Resources can be opened from the client's resource picker without calling a tool:

- `marae://project`: project summary.
- `marae://scenes`: scene list.
- `marae://assets`: asset summary.
- `marae://scene/Assets/Scenes/Main.scene`: serialized contents of that scene.
- The `marae://scene/{path}` template lets you select another relative scene path under `Assets/Scenes`.

Scene resources are read-only. Use `scene_*` tools to make changes.

## 6. Included prompts

- `create_marae_script(goal)`: guides the AI to create a C# script using the Marae API, inspect existing scripts, and write only under `Assets/Scripts`.
- `review_marae_scene(scenePath)`: guides a non-destructive review. The AI should inspect first and describe any content-removing changes.

Prompts are instruction templates for the AI client; they do not perform actions by themselves.

## 7. Security, backups, and limits

- The server accepts only a valid project root containing `Assets`.
- Scene and asset paths are restricted to expected folders and checked against root escapes, including symbolic links.
- There is no terminal, command execution, network access, or arbitrary computer-file reading.
- Scene edits and script updates save the previous version as `.mcp.bak`; replacement uses a temporary file.
- New and updated scripts must be under `Assets/Scripts`; reads also support the legacy `Scripts` folder.
- Limits: 1 MiB per MCP message, 8 MiB per scene, 256 KiB per script, and 2,000 assets per listing.
- The server does not run or compile scripts, start Play, edit arbitrary components, or update a scene already open in the editor.
- The MCP client handles authorization. Review write and delete operations before approving them.

## 8. Troubleshooting

**The client cannot find the server**  
Check the executable path, ensure `--mcp-server` appears before the project path, and confirm the project root contains `Assets`. Restart the MCP server in the client after changing its configuration.

**The AI sees the wrong project**  
Call `project_info`. If the name or path is wrong, correct the project root in the client configuration.

**A tool cannot find a scene**  
Call `list_scenes` and copy the returned path exactly. The path must be under `Assets/Scenes` and end in `.scene`.

**The wrong entity is changed or the entity is not found**  
Call `inspect_scene`, copy the exact name, and provide `occurrence` for duplicate names. The index starts at zero.

**An MCP edit disappears after saving in Marae**  
Close the project before editing with MCP. An editor holding a scene in memory can overwrite the file with an older version. Reopen or reload the scene after the operation.

**A created script does not work in Play**  
Creating a file does not attach it to an object or prove that it compiles. Open and compile the script in Marae, attach the C# Script component to an entity, and check the scene dependencies.

## 9. Example requests

- “Confirm the project with `project_info`, list its scenes, and identify the likely main scene. Do not make changes.”
- “Inspect `Assets/Scenes/Main.scene` and summarize its entities and components without saving changes.”
- “In the Main scene, create a platform named `PlatformTest` at `[0, 1, 0]`, scale it to `[4, 0.25, 4]`, then inspect the scene to confirm.”
- “Read `Assets/Scripts/CameraWASD.cs`, explain what it does, and do not edit the file.”
- “Review the scene and propose changes first. Ask before making any destructive change.”

## 10. Protocol and compatibility

The server uses MCP over JSON-RPC on `stdio`; it advertises tools, resources, and prompts without relying on a remote service. The modern revision uses `server/discover` and per-request metadata. Classic negotiation is also supported for clients compatible with the versions listed in [`MCP.md`](MCP.md). The server build has been confirmed; interoperability should be checked with the specific MCP client used on the machine.
