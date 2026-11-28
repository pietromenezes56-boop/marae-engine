# Marae Engine MCP Server

For the full setup walkthrough, argument examples, resources, and prompts, see [MCP_TOOL_TUTORIAL.md](MCP_TOOL_TUTORIAL.md).

The local MCP server lets a Model Context Protocol client inspect and edit a Marae project. It uses JSON-RPC over `stdio`; it does not open the graphical editor, start the renderer, or connect to the internet. `stdout` is reserved for MCP messages and diagnostics go to `stderr`.

## Setup

Build the Marae Debug or Release x64 configuration. Configure your MCP client to launch the executable with `--mcp-server` followed by the absolute path to a project root:

```json
{
  "mcpServers": {
    "marae": {
      "command": "C:/path/to/MaraeEngine.exe",
      "args": ["--mcp-server", "C:/path/to/YourProject"]
    }
  }
}
```

The project root must contain `Assets`. Restart or reload the MCP server in your client after changing its configuration. The server process stays open for as long as the client keeps the `stdio` session active.

## Available capabilities

### Tools

- `project_info`: basic project metadata and a short scene list.
- `list_scenes`: `.scene` files under `Assets/Scenes`.
- `list_assets`: files under `Assets`, with a configurable limit of up to 2,000 entries.
- `inspect_scene`: serialized names, primitives, transforms, and components.
- `scene_create_entity`: creates a geometric primitive and saves the scene.
- `scene_set_transform`: updates position, quaternion, and/or scale by name and occurrence.
- `scene_delete_entity`: removes an entity; a parent with children cannot be removed.
- `read_script`: reads C# files in `Assets/Scripts` or the legacy `Scripts` folder.
- `create_script`: creates scripts in `Assets/Scripts` without overwriting existing files.
- `update_script`: replaces an existing script in `Assets/Scripts`.

For duplicate names, `occurrence` is zero-based and follows the order in the serialized hierarchy. `rotationQuaternion` uses `[x, y, z, w]`.

### Resources

- `marae://project`
- `marae://scenes`
- `marae://assets`
- `marae://scene/<relative-path>`

### Prompts

- `create_marae_script`: guides the model to use the Marae API and save scripts only under `Assets/Scripts`.
- `review_marae_scene`: guides a non-destructive scene review before suggesting edits.

## Safety and limits

- The server accepts only a valid project root containing `Assets`. Paths are resolved and checked against root escapes, including symbolic links.
- It does not provide a terminal, command execution, network access, or arbitrary reads outside the project.
- Scene edits and script updates keep the previous file as `.mcp.bak`; replacement uses a temporary file.
- New and updated scripts are restricted to `Assets/Scripts`; reads also support the legacy `Scripts` folder.
- Limits: 1 MiB per JSON-RPC message, 8 MiB per scene, 256 KiB per script, and 2,000 assets per listing.
- The server edits files on disk, not a scene already loaded in the editor. Save and close the project before editing files that the editor has open; otherwise, a later editor save may overwrite MCP changes.
- The MCP client controls authorization for tool calls. Review write and delete operations before approving them.

## Protocol compatibility

The server uses JSON-RPC over `stdio`, advertises tools, resources, and prompts, and does not depend on a remote service. It supports the modern `2026-07-28` revision through `server/discover` and per-request metadata, and classic `initialize` negotiation through `2025-11-25` and earlier documented revisions. It implements `ping`, listing and reading, templates, and tool calls. Each protocol message is one JSON line on `stdin`/`stdout`.
