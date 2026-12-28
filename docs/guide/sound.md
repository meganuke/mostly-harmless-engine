# Sound

This topic covers sound nodes and the MCP tool `set_sound`, and how game code must read project files so that sounds and other files are found in a packaged game.

## Sound nodes

Create a sound with `create_node(kind="sound")` and then configure it with `set_sound`. A node without a sound answers `no_sound_on_node`.

| Field | Values | Notes |
| --- | --- | --- |
| `clip` | path, for example `audio/beep.wav` | Relative to the project's content folder. `list_clips` lists the `.wav` files under `Content/audio`. |
| `volume` | number | |
| `loop` | bool | |
| `spatial` | bool | |
| `playing` | bool | |
| `playOnLoad` | bool | |
| `mute` | bool | |
| `pitch` | number | |
| `bus` | `sfx`, `music`, `master` | Another name answers `bad_bus`. |
| `refDistance` | number | |
| `maxDistance` | number | |

A scene's sounds are silent in the editor: nothing starts by itself there. `set_sound(playing=true)` starts one at once, and `playing=false` stops it. In the game a sound starts when its scene loads if `playOnLoad` or `playing` is true.

### File formats

A sound node plays `.wav` files. The combo boxes of the inspector, for the clip and for each variation, list `.wav` only.

A sound node does not decode ogg. An `.ogg` that is already saved in a scene stays in the file and does not play.

### Variations

A sound can hold `clips`, a list of paths.

- With zero or one file the sound uses `clip`.
- With two or more files it picks one at random on each play.
- In a loop, when a file ends it picks another one, and it does not repeat the last one if there is another file.
- A file that is missing is skipped.

The editor accepts `clips` in `set_sound` (a value that is not a list of strings answers `bad_clips`), but the Python schema of the MCP tool does not declare it. Do not pass it. To build that list, use the inspector, or tell the user that the list has to be set there.

`get_node` includes `clips` when the list is not empty.

### Nothing plays by itself

A sound needs `playOnLoad`, or a behaviour that calls the audio API. See `docs/audio.md` for the API.

The editor is not the place to judge the volume of the game.

## Read project files from game code

Game code reads project files with the engine's IO library, `mh::files` (`MostlyHarmless/Files.h`). It detects by itself whether the file is loose or inside a pack.

- `mh::files::exists(path)`
- `mh::files::readText(path, text)`
- `mh::files::read(path, bytes)`
- `mh::files::TextStream in(path)`, which is used like a `std::ifstream`. A `.json` from the pack arrives as text.

The path is the one that `mh::resolveResourcePath(...)` returns.

The "optimized" package keeps the project's files inside `content.mhpack`. `std::ifstream`, `fopen` and `std::filesystem::exists` do not see inside it. A game that uses them for project files works in the editor and in the development package, and fails without any warning in the optimized package. A game that loads its sounds that way ends up with no sound at all.

Files outside the project (saved games, settings) do use the standard library.

For the package to carry a file, something has to name it:

- a scene, or
- the code, with the file's path, the id of an asset, or the start of the path when the code builds the rest at run time (`"audio/sfx/" + id + ".wav"`).

A name that is built without that start goes in `build.keep` of `project.json`. `Build/left-out-files.txt` lists what was left out of the package.

For packaging, see `guide(topic="build")`.
