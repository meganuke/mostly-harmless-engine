# Editor MCP server

A stdio MCP server in Python (`mh_editor_mcp/server.py`). Each tool sends one JSON command over
TCP to the running editor (`mh_editor_mcp/client.py`) and returns the editor's answer. The
editor's side is `Editor/src/McpHost.cpp` and `Editor/src/Mcp*.cpp`. `README.md` says how to
install and run it.

## Adding or changing a tool

1. The command in the editor (`Editor/src/Mcp*.cpp`): it validates its arguments and answers an
   error code in `snake_case` when it refuses.
2. The typed tool in `server.py`: one `@mcp.tool()` function whose arguments are the ones the
   command accepts, and nothing else. An agent can pass only what this signature declares.
3. The docstring is what an agent reads before calling: what the tool does, each argument with
   its range and default, the error codes. Write it in English.
4. Its entry in `docs/editor-mcp.md`, and in the topic of `docs/guide/` it belongs to. If the
   tool is new, add it to `docs/guide/tools.md`.

## Rules

- A tool that waits longer than `DEFAULT_CALL_TIMEOUT_S` (8 s) passes its own timeout, set above
  the editor's wait for that command (`IMPORT_CALL_TIMEOUT_S`, `BATCH_CALL_TIMEOUT_S`,
  `BEHAVIOUR_CALL_TIMEOUT_S`). `docs/editor-mcp.md` lists the pairs.
- The client refuses a host that is not loopback. Keep it so.
- `guide` and the `mh-guide://{topic}` resource read `docs/guide/` and do not call the editor.
  A new topic is a new `.md` file there, plus its line in `docs/guide/index.md`.
- Check that the file still loads after a change: `uv run --directory tools/mh_editor_mcp python
  -c "import mh_editor_mcp.server"`.
