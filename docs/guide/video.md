# Video

This file covers video playback: importing a video, a screen in the scene, a video widget in the UI, cutscenes from a behaviour, and the debug commands. The full reference for video is `docs/video.md`.

The engine plays `.mpg` files: MPEG-1 video and MP2 sound.

## Import a video

`import_video(path, frameRate?, maxWidth?, quality?)` brings a video into `videos/`.

- A `.mpg` is copied as it is. If it is not MPEG-1 the call answers `not_mpeg1`.
- `.mp4`, `.mov`, `.webm`, `.avi`, `.mkv`, `.m4v` and `.wmv` are converted with ffmpeg, which has to be installed. Without it the call answers `ffmpeg_not_found`.

The reply carries `file`, `width`, `height`, `frameRate`, `duration` and `hasAudio`.

## A screen in the scene

1. Take the node that has the mesh and give it a material of its own. The video goes into the albedo of the node's materials, and a shared material shows it everywhere that material is used.
2. `create_node(kind="videoPlayer", parent=<that node>)`.
3. `set_video_player(name, clip, loop?, playOnLoad?, volume?, muted?, bus?, materialSlot?)`.

The reply says whether the clip can be read (`readable`).

The editor shows the first frame. The game plays the video, and the game's pause stops it.

The editor's primitive cube shows textures upside down (its v coordinate goes up), and the video too.

## A video in the UI

`ui_create(kind="video", video="videos/x.mpg", fit="contain")` creates a video widget.

| Field | Values |
| --- | --- |
| `video` | The video file, for example `videos/x.mpg`. |
| `loop` | bool |
| `autoplay` | bool |
| `volume` | number |
| `muted` | bool |
| `fit` | `stretch`, `contain`, `cover` |

`ui_set` changes the same fields. On a widget that is not a `video` they answer `video_fields_video_only`.

A document is not saved while it has a `video` widget without a video.

## Cutscenes from a behaviour

```cpp
#include "MostlyHarmless/Cutscene.h"

session->cutscene->play("videos/intro.mpg", options, [](bool skipped) { ... });
```

- The cutscene is drawn on top of everything and pauses the world.
- It is skipped with the `skip` action, Escape, Return, Space, a click, or A, B or Start on the gamepad.
- What is pressed while it lasts does not reach the game's actions.

## Debug server

These commands go to the game's debug port (see `guide(topic="debugging")`).

- `{"type":"cutscene","clip":"videos/intro.mpg"}` plays a cutscene. It takes `skippable`, `pauseWorld` and `volume`. `"stop":true` cuts it. Without fields it answers the state.
- `{"type":"video"}` lists the `VideoPlayer` objects of the scene (`time`, `playing`, `held`, `frame`). With `node` and `action` (`play`, `pause`, `stop`, or `seek` with `seconds`) it controls one.
