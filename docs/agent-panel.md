# Agent panel

The editor has a window for working with a coding agent without leaving it: the agent runs in the project's folder, uses the editor's MCP tools, and its conversation is a panel beside the Inspector. This file says how the panel is used, which agents it starts and how, and how the code behind it is built.

The editor talks to an agent over the Agent Client Protocol, version 1. Any agent that speaks it can be used. The agent is a program of the user's: the editor starts it and ends it, and the agent works with the account the user signed in with in the agent's own program.

## Using it

### The agents

Settings → Agents... is where the user says which agents there are.

- **Add** offers the agents the editor knows how to start (the table below) and "Another agent...", which is empty.
- An agent has a name, a command, arguments and variables:

| Field | Meaning |
| --- | --- |
| Name | What the panel shows. No two agents have the same name, and a name is kept without the blanks round it. |
| Command | The agent's program: its path, or its name when its folder is in `PATH`. |
| Arguments | With blanks between them. One with a blank in it goes between double quotes. |
| Environment | Variables for the program, one `NAME=value` a line, set over the editor's own. |

- Under the fields the window says where the command was found, or that it was not.
- The agents are kept for the user on the computer, in `agents.json` beside the editor's list of projects, and not in the project. Two editors open at once share the file: each keeps what the other added or changed.

| System | Folder |
| --- | --- |
| Windows | `%APPDATA%\MostlyHarmless` |
| macOS | `~/Library/Application Support/MostlyHarmless` |
| Linux | `$XDG_CONFIG_HOME/MostlyHarmless`, or `~/.config/MostlyHarmless` |

The agents the editor knows how to start, each by the command its makers give:

| Name | Command |
| --- | --- |
| Claude | `npx -y @agentclientprotocol/claude-agent-acp` |
| Codex | `npx -y @agentclientprotocol/codex-acp` |
| Gemini CLI | `gemini --acp` |
| GitHub Copilot CLI | `copilot --acp` |
| Cursor | `cursor-agent acp` |
| OpenCode | `opencode acp` |
| Goose | `goose acp` |
| Kiro | `kiro-cli acp` |
| Junie | `junie --acp true` |
| Mistral Vibe | `vibe-acp` |

- The first two are adapters that `npx` fetches the first time they are asked for, so they need Node.js and the first start takes a while. The others are the agent's own program, which has to be installed.
- A command changes with an agent's versions. The user's copy of an agent can be changed, and the editor installs and updates nothing.

### The window

View → Agent shows the panel. The first time it goes beside the Inspector; where the user puts it afterwards is kept with the rest of the layout. A panel that was shown when the editor closed is shown again when it opens. The agent goes on working while the panel is not shown, and ends when the editor closes.

- **The agent and Start.** The list at the top chooses the agent that Start runs. Writing a message while no agent runs starts the chosen one, and the message goes to it when it is ready. "Stop agent" ends the agent's program; the conversation stays to be read, and Start begins a new one.
- **Options.** Under the agent's name are the options the agent offers for the session, such as its mode, its model and how much it thinks: a list each, or a switch. They are the agent's, so they differ from one agent to another.
- **Writing.** Enter sends. Shift+Enter and Ctrl+Enter begin a new line; on a Mac, Cmd+Enter and Ctrl+Enter do. A message that begins with `/` lists the agent's commands that begin the same way.
- **While the agent answers.** The buttons are Queue and Stop. A message sent then, with Enter or with Queue, waits in a queue shown over the field, and goes by itself when the agent ends its turn, one message a turn, in the order they were sent. The cross beside a message takes it out. Stop asks the agent to stop what it is doing and keeps the agent; the turn then ends, and the next message of the queue goes. If the agent's program ends while messages wait, or the agent answers a message with an error and no turn (its limit of use, its service away), they are put back in the field, before what was being written: the rest would meet the same answer.
- **Files.** A file let go of over the panel, or chosen with the `+` button, goes with the next message: its name is shown over the field, with a cross that takes it out, and up to eight go with one message. A picture (PNG, JPEG, GIF, WebP, up to 3.75 MB) is given whole to an agent that says it takes pictures. Any other file, a larger picture, and every file for an agent that does not take pictures, goes as a link to the file, which the agent reads by itself. The pointer over a file's name shows its whole path and which of the two ways it goes, and the picture when it is one.
- **A picture from the clipboard.** Ctrl+V in the field (Cmd+V on a Mac) pastes the text the clipboard holds. When it holds a picture and no text, the picture goes with the next message as a file, like one chosen with `+`.
- **"Tell it what is selected".** With it on, a message goes with a line that says which scene is open and which node is selected, marked as context and not as a request. The line is not shown in the conversation. A message that begins with `/` goes without it: a command has to open its message.
- **Tokens.** Once the agent tells, the bottom right shows how much of its context the session uses.

### What the agent is given

- The project's folder, where its program starts and its session works.
- The editor's MCP server, the same one the project's `.mcp.json` names, on the port this editor listens on. The panel says so when the session has no tools of the editor's, and why: the editor's MCP server is off, `tools/mh_editor_mcp` of the engine's folder is not found, or `uv` is not found in `PATH`. `uv` is looked for in the editor's `PATH` and given to the agent by its whole path, so an agent whose own `PATH` is set in its Environment needs no `uv` there.
- None of the editor's files and no terminal: the agent reads, writes and runs with its own tools.

### The conversation's text

- The text of the conversation is selected with the pointer: a drag selects from where the button went down to where it is, across paragraphs and across pieces of the conversation, taking the conversation with it past the top or the bottom of what shows, and a double click selects a word. Ctrl+C copies what is selected, whether or not it still shows, and so does "Copy what is selected" in the menu of the right button; "Copy" there copies the whole piece. While text of the conversation is selected and the conversation has the keys, Ctrl+C is the panel's alone: the editor does not copy its selected node with it. One press on the text, or Escape, lets go of the selection.
- What is copied is the text as it is drawn, a line for each paragraph, with the mark of a list's entry, of a heading and of a block of code put back. The marks of bold (`**`) are not drawn: those that are a pair, one with a letter after it and the next with a letter before it. Two stars in a span of code, beside a slash (`src/**/*.cpp`) or with no pair stay.
- A file or a folder the text names is opened by a click on its name with Ctrl held (Cmd on a Mac): the name is underlined while the pointer is on it. A name is a word with a `.` or a slash in it that is a file or a folder that is there, from the project's folder or from a disk's root. The marks round it do not count (quotes, brackets, a full stop), nor a line after it (`a.cpp:42`, `a.cpp#L42`); of a Markdown link it is what is between the round brackets, and a `file://` address is its path. A name of another machine (`//host/share`) is no name, nor one with a byte that is no letter in it (the `%00` of an address): the text is the agent's and its tools', and neither is asked of the system.
- What is opened is opened with the program the system has for it when it is something to read or to look at: text, code, a picture, a sound, a film, a model. A folder is shown in the file manager and never started: on a Mac, one whose name has an ending (a program is such a folder) is shown in the folder it is in. Anything else, a program or a script among them, is shown in its folder and not started.

### The conversation

| What | How it is shown |
| --- | --- |
| The user's messages | On a ground of their own, with the names of the files that went with them. The pictures among those files are shown too, each whole in a small square of its own, and larger while the pointer is on one. That is for a message sent in this run: of one an agent tells again, a file is a link in the text. |
| The agent's answer | Its Markdown as far as one letter of one weight goes: headings, lists, blocks of code and paragraphs. The marks of bold are left out; tables and links are shown as written. |
| The agent's reasoning | Folded under "Thinking". |
| A tool the agent uses | A line with its title and its state (waiting, running, done, failed, cancelled). Unfolded: the files it touches, what it gave back, a change as the lines taken out and put in, and its arguments. |
| The agent's plan | A list of steps: done, in hand, to do. |
| Notices | What the agent tells of itself, a turn that ended early, a message the agent could not take. |

- A right click on a piece copies its text.
- A change shows the lines that differ with two lines either side, and no more than 80 lines of each kind. A tool's output shows its first 6000 letters, and a line its first 16 000.

### Leave

When the agent asks before it uses a tool, the tool is shown unfolded with what it would do, and under it a button for each answer the agent offers, such as Allow, Always allow and Reject. The panel answers nothing by itself: the agent waits until the user chooses or stops the turn. What "always" covers is the agent's to remember.

### Signing in

An agent that wants a sign-in before it opens a session says so in the panel. A way to sign in that the agent carries out by itself is a button. Any other way is done in the agent's own program, after which the agent is started again.

### When the agent ends

The panel shows why: the program's exit code and the last line it wrote to its error stream, with the rest of what it wrote folded under it, and "Start again". A message that was waiting for the agent goes back to where it is written.

### Going on with a conversation

The panel keeps the conversations with each agent in each project, from one run of the editor to the next: the last twenty. While no agent runs and the chosen agent has some in the open project, the panel lists them, the last one first, each by when it was last gone on with and the user's first words in it:

- A click on one starts the agent and asks it to bring that conversation back. The agent tells it again, and it is shown as it was: the user's messages, the answers, the tools. It is then the last of the list.
- The cross beside one takes it out of what is kept. The agent's own copy is the agent's.

A message written in the field begins a new conversation instead, which is kept beside the others. Not every agent brings a conversation back, and an agent may no longer have one: the agent then begins a new conversation, and a notice says so. A message written while the conversation was being asked for was meant for it: it is put back in the field and not sent to the new one by itself, and the conversation kept stays kept until the user sends something.

What is kept is the agent's name for the conversation and the user's first words, not the conversation: that stays with the agent. It is in `agent-panel.json`, beside `agents.json`, with whether the panel was shown. The editor writes its user files whole, into a file beside the one that then takes its place, so an editor that reads one while another writes it has it as it was or as it is, never half of it.

## Inside

| File in `Editor/src` | What it is |
| --- | --- |
| `AgentProcess` | Starts a program and holds its three pipes. |
| `AgentClient` | Speaks the protocol and keeps the conversation. |
| `AgentSettings` | The user's agents, what the panel keeps between runs, and how both are written to a file. |
| `AgentPanel` | The two windows. It draws what the client keeps. |
| `EditorAgent.cpp` | The editor's side: what the panel is told each frame, the font of the conversation, the files of the agents and of what the panel keeps. |

The first four depend on nothing of the editor's or the engine's. `AgentTests` checks the first three without a window, and `EditorTests` draws the panel's two windows with none and checks them (`docs/testing.md`).

### AgentProcess

`AgentProcess` starts a program with its standard input, output and error as pipes the editor holds. It knows nothing of what is said over them.

`start` takes a `Launch`: the `program`, its `arguments` (each reaches the program whole), an `environment` set over the editor's own, and the `directory` it starts in.

- A name alone is looked for in the folders of `PATH`: the `PATH` of `environment` when it has one, else the editor's. The folder the editor is in is not looked in.
- A name with a folder in it is taken from `directory`.
- On Windows the ending may be left out. `.com`, `.exe`, `.bat` and `.cmd` are tried in that order, so `npx` finds `npx.cmd`.
- `findProgram` gives the file a name stands for by the same rules.
- `start` returns false with the reason when the program is not found, the folder is not there or the system refuses.

On Windows a `.bat` or `.cmd` file is run by `cmd.exe`, with every argument between quotes. An argument with a quote, a percent sign or a line break is refused, because `cmd.exe` would read it by its own rules; `start` then fails and nothing runs.

What the program gets:

- Its three standard streams, and no other handle of the editor's.
- No window. On Windows the programs it starts share its hidden console, so they open none either.
- On Windows, a job: the programs it starts end with it, and all of them end when the editor does, however the editor ends.
- On Linux and macOS, a process group of its own, which `kill` ends. A program that leaves the group is not reached.

| Call | What it does |
| --- | --- |
| `readOutput`, `readError` | Wait for bytes. They give 0 at the end of the stream, once the program is gone, and after `kill`. |
| `write` | Waits until all of it is written. False when the program no longer reads. |
| `closeInput` | Ends the program's standard input, which is how a program is asked to leave. |
| `wait`, `exited` | Whether the program has ended, and its exit code. |
| `kill` | Ends the program and what it started, and ends the reads and the write that wait. |
| `close` | Lets go of the pipes and the program, ending it first if it still runs. |

One thread may read the output, another the error stream and a third write and close the input, all at once. `start`, `kill` and `close` belong to the thread that owns the object, and `close` comes after the other threads are done with it. A write to a program that has gone fails; on Linux and macOS the `SIGPIPE` it raises is held back for the writing thread, so it does not end the editor.

### AgentClient

`AgentClient` is the editor's side of the protocol: JSON-RPC messages, one a line, on the program's standard input and output. It opens one session in the project's folder. Every call belongs to one thread. Three threads of its own read the output, read the error stream and write; `update()` takes what they read, so nothing the client holds changes between two calls of it.

`start` takes `Settings`: the agent's `launch`, the `project` folder, the `mcpServers` the agent is told to start, and the editor's version. It returns false with the reason when the project folder is not there, an MCP server's program is not found or the agent's program cannot be started. Then, as `update()` is called:

1. The client sends `initialize` with protocol version 1, its name (`mostly-harmless-editor`) and what it can do: switches among the options (`session.configOptions.boolean`) and notices (`session.notices`).
2. An agent that answers with another version ends the conversation: the state is `Failed` and `error()` names both versions.
3. The client sends `session/new` with the project's folder as `cwd` and the MCP servers. Each server is given by the full path of its program (`findProgram`), its arguments and its variables.
4. With the session's id the state is `Ready`.

With `Settings::resumeSession`, the id of an earlier session, step 3 is `session/load` with that id, the same `cwd` and the same servers, when the agent said it brings sessions back (`agentCapabilities.loadSession`):

- The agent tells the conversation again as updates, the user's messages among them (`user_message_chunk`), and then answers. The state is `Ready`, and `resumed()` is true.
- A message of the user's was sent as a note, the words, and a link or a picture for each file. Told again, the note is left out: it is known by its beginning (`kNoteOpening`), alone or in one piece with the words after it. The words open a `User` item, so two messages one after the other are two; a link or a picture goes with the words before it, on a line of its own. When the agent names its messages (`messageId`), a piece goes with the message of its name.
- An agent that answers with an error has its pieces of the conversation taken out, and the client sends `session/new`: a notice says why the earlier one did not come back.
- An agent that did not say `loadSession` is not asked: the client sends `session/new`, and a notice says the agent brings none back.
- An agent that wants a sign-in first is asked for the same session again after it.

| State | Meaning |
| --- | --- |
| `Stopped` | No program. |
| `Starting` | The program runs and the session is not open yet. |
| `SignIn` | The agent answered `session/new`, `session/load` or a prompt with "authentication required" (-32000) and offers ways to sign in. |
| `Ready` | Waits for a prompt. |
| `Working` | Answers a prompt. |
| `Failed` | The program ended or the session did not open. `error()` says why. |

What it keeps, with `revision()` going up at every change:

| Call | What it gives |
| --- | --- |
| `items()` | The pieces of the conversation, in the order they began: `User`, `Agent`, `Thought`, `Tool`, `Plan`, `Notice`. A piece changes in place while the agent goes on with it. |
| `permissions()` | What the agent waits for the user's word on, each with its choices (`allow_once`, `allow_always`, `reject_once`, `reject_always`) and the id of the tool it is about. |
| `options()` | What the agent lets the user set: a choice among values, which may come in groups, or a switch. `category` is the agent's hint of what it is for (`mode`, `model`, `model_config`, `speed`, `thought_level`). |
| `commands()` | The commands the agent takes as a prompt that begins with `/name`. |
| `signInMethods()` | The ways to sign in the agent offers. |
| `log()` | The last 200 lines of the program's error stream, and of what it wrote to its output that was no message. |
| `stopReason()` | How the last turn ended: what the agent said (`end_turn`, `max_tokens`, `max_turn_requests`, `refusal`, `cancelled`), or `error` when it answered the prompt with an error and no turn. |
| `usedTokens()`, `contextTokens()` | The session's context in use and its size, once the agent tells. |
| `agentName()`, `agentVersion()`, `sessionId()` | What the agent said of itself, and the session. |
| `keepsSessions()`, `resumed()` | Whether the agent said it brings a session back, and whether the open session is one it brought back. |

- Pieces of one message are one `Agent` item; another message id, or anything in between, begins a new one.
- An update of a tool changes only what it names, and a list it names takes the place of the one before.
- A turn has one `Plan`: the agent sends the whole list again when a step changes.
- The agent's modes of the older kind (`modes` in the answer to `session/new`) are one option with the id `mode`, set with `session/set_mode`. An agent that gives `configOptions` is taken by those.
- An option of a kind the client does not know is left out.
- A content block that is no text is kept as text: a link for a resource, `[image]`, `[audio]`.

| Call | What it does |
| --- | --- |
| `prompt(text, error, note, files)` | Sends the user's text. Only when `Ready`. `note` goes to the agent before the text, as a piece of its own, and is not kept among the items; it begins with `kNoteOpening`, by which it is known when an agent tells a conversation again. A text that begins with `/` is a command and goes without the note. `files` go after the text: a picture as an `image` block (base64, with its `mimeType` and the file's address) when `takesImages()` and it is no larger than `kMostImageBytes`, any other file as a `resource_link`. With files the text may be empty. A file that is not there stops the message: nothing of it is kept or sent. The `User` item keeps the files' names in `attached` and the files in `attachedFiles`, by which the panel shows the pictures among them. |
| `takesImages()` | Whether the agent said, in its answer to `initialize`, that it takes pictures in a prompt (`agentCapabilities.promptCapabilities.image`). |
| `cancel()` | Sends `session/cancel`, answers every permission the agent waits for as cancelled and marks the tools that were running as cancelled. The state stays `Working` until the agent ends the turn; what it still tells of a tool is taken. |
| `answerPermission(key, choice)` | The user's answer: one of the permission's choices. |
| `setOption(id, value)`, `setSwitch(id, on)` | Ask the agent to change an option. `options()` changes when the agent answers with the whole list. |
| `signIn(method)` | Asks the agent to sign in by one of its methods. Only a method of type `agent` can be carried out. |
| `stop(grace)` | Closes the program's input, gives it that many milliseconds to leave, then ends it and what it started. The conversation stays to be read. |

A permission is never answered by the client on its own with a choice. It answers "cancelled" for the user in four cases: `cancel()`, a turn that ended with the question open, a question asked while no turn runs, and a question that names no tool or offers no choice.

What does not belong to the conversation:

- A request for anything but a permission is answered with "method not found" (-32601).
- An update of a kind the client does not know, an update that names another session, a notification it does not know and an answer to nothing it asked are left alone.
- A line of the output that is no JSON object goes to `log()`.
- A line of more than 64 MB ends the conversation.
- The user's own words that the agent sends back (`user_message_chunk`) are not shown a second time. While a session is brought back they are the user's messages of the conversation, and are kept.

When the program ends:

- The end of the program's output ends the conversation: the state is `Failed`, and `error()` gives the exit code and the last line of the error stream.
- A program that has ended while its output stays open, held by a program it started, is taken as ended 250 ms later.
- A write the program does not take ends it the same way.
- In each case the client ends what the program started and joins its threads before the state changes, so a `Failed` client holds no program.

### AgentSettings

`AgentSettings` is the list of `AgentProfile` (name, command, arguments, environment) and the name of the chosen one. `current()` gives the chosen agent, or the first when the chosen one is gone.

- `agentSettingsToJson` and `agentSettingsFromJson` are the file's form: `{ "agents": [ { "name", "command", "arguments": [...], "environment": { "NAME": "value" } } ], "chosen": "name" }`. Reading takes what is well formed and leaves the rest out: an agent with no name or no command, a second agent of a name, a value of another kind.
- `knownAgents()` is the table above.
- `rename` gives an agent another name: without the blanks round it, as the file gives a name back, and never an empty one or another agent's.
- `mergeAgentSettings(base, mine, theirs)` is what to write when the file may have been written since it was read, by another editor that is open: `base` is the list as last read or written, `mine` as it is now, `theirs` as the file has it. An agent the other added is kept, one it took out goes unless it was changed here, of one both have the copy changed here wins, and what was added, changed or taken out here stays so.
- `splitArguments` and `joinArguments` turn the Arguments field into a list and back. Inside double quotes a backslash keeps the quote or the backslash after it; anywhere else it is a backslash, as in a Windows path.
- `splitEnvironment` and `joinEnvironment` do the same for the Environment field. A line with no `=` or no name is left out, and a name given twice keeps the last value.

`AgentPanelKept` is what the panel keeps beside the agents: `open`, whether it was shown, and `sessions`, the conversations of each agent in each project as an `AgentKeptSession` each (the project's folder, the agent's name, the agent's id of the session, the user's first words in it and when it was last kept, in seconds since 1970).

- `keep` puts a conversation last in the list, in the place of the one of its id when that is kept already. An agent has twenty in a project and the list holds 200: the oldest go.
- `find` gives the last one of an agent in a project, `of` all of them, the last one first, and `forget` takes one out by its id.
- `agentPanelKeptToJson` and `agentPanelKeptFromJson` are the file's form: `{ "open": true, "sessions": [ { "project", "agent", "sessionId", "title", "when" } ] }`. Reading takes what is well formed and leaves the rest out.

### AgentPanel

`AgentPanel` owns the client and the settings and draws two windows, "Agent" and "Agents". The editor calls `draw(context)` once a frame whether the panel is shown or not, which is also where the client's `update()` is called.

`AgentPanelContext` is what the editor tells it: the project's folder, the editor's version, the line about the selection, the font of the conversation, a function that gives the MCP servers of a session when an agent is started, the files let go of over the editor's window in the frame and where, a function that asks the user for a file (`pickFile`), one that opens a file or a folder the conversation names (`openPath`), one that gives a picture's file as a texture to draw (`picture`) and one that writes the clipboard's picture to a file (`pastePicture`). Without `pickFile` the panel has no `+` button, without `openPath` a name is no more than text, without `picture` a picture that goes with a message is shown by its name alone, and without `pastePicture` only text is pasted.

- `load` and `save` read and write the user's agents; the editor sets them to the `agents.json` file. The panel reads the file again when the Agents window is opened and before every write, and writes what `mergeAgentSettings` gives: the file may have been written by another editor that is open. What it takes as last written is what a reading of the file gives back, so an agent added empty, which has no command yet and is not read from the file, stays in the window until it has one.
- `loadKept` and `saveKept` read and write the `AgentPanelKept`; the editor sets them to the `agent-panel.json` file. The panel reads it at its first `draw`, which is where `open` becomes true when it was kept so, and writes it when `open` changes and when the conversation to keep does. A write is made over what the file has at that moment: another editor that is open keeps its own conversations there.
- A conversation is kept once the user has said something in it, under the project's folder and the name of the agent that runs, and known by the first line of the user's first message, up to 80 letters. `keptSession(context)` gives the last one of the chosen agent in the project, `keptSessions(context)` all of them, and `start(context, resume)` starts the agent with a session to go on with.
- A message sent while no agent runs starts the chosen agent and waits in the panel until the state is `Ready`. If the agent does not start, the message goes back to the field.
- A message sent while the state is `Working` goes to the queue (`queued()`), and `sendQueued` sends the first of it in the frame the state is `Ready` again. With the state `Stopped` or `Failed`, or `Ready` after a turn that ended in `error`, the queue goes back to the field.
- What could not be sent goes back to the field through `setWritten`, before what is being written there.
- `wantsCopyKey()` is true in a frame in which text of the conversation is selected and the conversation has the keys: the editor leaves Ctrl+C to the panel then. A Copy is asked for in one frame and taken in the next, which draws all of what is selected, on the window or off it.
- A text put in the field from outside it (`setWritten`) makes the field anew: a field that is being written in keeps its own text, and would write it over what was put.
- Each text of the conversation is a run (`TextRuns`): laid out in lines as the interface wraps a text, with a button of no look over it that takes the press, so that a drag selects and does not move the window. A place in the text is a piece of the conversation, a run of it and a byte of the run (`TextSpot`), and what is selected is from one place to another. The letters of a run are only there while it is drawn, so what is selected is gathered as the runs are drawn (`selectedText()`), and a Copy is taken a frame after it is asked for, with the selected pieces that are off the window drawn for it.
- `agentPathNamed(word, project)` gives the file or the folder a word names, or nothing. The disk is asked once for each word the pointer comes to with the key held.
- `agentFileHint` gives what is said of a file that goes with a message: a link, a picture, a picture too large to go whole, or, while no agent runs, that it depends on the agent.
- A piece of the conversation that is off the window and has not changed keeps its height and is not laid out again.
- The conversation stays at its end while the user is there, and is brought to it by a message sent and by a change of state.

### The editor's side

`EditorAgent.cpp` holds what ties the panel to the editor:

- `setUpAgentPanel` runs once, after the interface is made. It sets the panel's `load` and `save` and its `loadKept` and `saveKept`, and adds a second font, DejaVu Sans at 15 pixels, for the conversation: the interface's own font has only Latin-1, and an agent writes arrows, dashes and ticks. The font is the player's `ui/fonts/DejaVuSans.ttf`, looked for beside the game the editor packages and in the engine's `Content` folder. Without the file the conversation uses the interface's font.
- `agentSelectionNote` writes the line about the open scene and the selected node, with the node's path as the MCP tools take it.
- `agentMcpServers` gives the editor's server as `.mcp.json` does (`uv run --directory <engine>/tools/mh_editor_mcp python -m mh_editor_mcp`, with `MH_EDITOR_HOST` and `MH_EDITOR_PORT`), `uv` by the whole path it has in the editor's `PATH`, or says why not.
- `Editor::onEvent` keeps the files let go of over the editor's window (`SDL_DROPFILE`) with where the pointer was, and `drawAgentPanel` gives them to the panel, which takes those let go of over its own window. No other window of the editor takes a file that way.
- `pickFile` is the system's dialog for any file (`openAnyFileDialog`), with pictures offered first.
- `picture` is `Editor::filePicture`: the file read once for what it is (its size and the time it was written) as a picture of 256 pixels at its longest, kept with the Asset Library's pictures.
- `pastePicture` is `clipboardPictureToFile` (`NativeDialog`), which writes a PNG into a folder of the user's own, a file for each picture pasted: `mh-agent-pasted` in the user's temporary folder on Windows, and elsewhere in the session's folder for the user (`XDG_RUNTIME_DIR`) or `mh-agent-pasted-<user id>` in the temporary folder, which nobody else reads; a folder of that name that is somebody else's is not written in. On Windows it takes the clipboard's PNG as it is, or its bitmap, whose fourth byte is how much shows only in a picture that uses it so (`clipboardRowsToRgba`): a picture taken of the screen shows whole. On macOS it asks `osascript` for the clipboard as a PNG; on Linux it asks `wl-paste`, then `xclip`, each for two seconds at most.
- `openPath` is `openNamedPath`: the program the system has for the file when its extension is one of those that are read or looked at, the file manager for a folder, and the file shown in its folder for anything else.
- The panel is closed with the editor: `onShutDown` stops the agent before the interface is taken down.
