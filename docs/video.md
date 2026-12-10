# Video

This file covers video playback: the file format, how to import a video, and the three places a video can show (on a mesh, in the UI, and over the whole game as a cutscene).

The engine plays MPEG-1 video with MP2 sound in an MPEG program stream: a `.mpg` file. One decoder, [pl_mpeg](https://github.com/phoboslab/pl_mpeg) (`Engine/third_party/pl_mpeg`, MIT), does it on the desktop and in the browser.

A video shows in three places:

- **On a mesh.** A `VideoPlayer` on the node puts the picture in the albedo of its materials: a television or a screen in the scene.
- **In the UI.** A widget of type `video`.
- **Over the whole game.** A cutscene, played with `Session::cutscene`.

## Make a .mpg

### Import in the editor

**File > Import Video...**, or the MCP tool `import_video`, brings a video into the `videos/` folder of the project.

- A `.mpg` or `.mpeg` file is copied as it is. It has to be MPEG-1.
- `.mp4`, `.mov`, `.webm`, `.avi`, `.mkv`, `.m4v`, `.wmv`, `.flv` and `.ogv` are converted to `.mpg` with ffmpeg. The original goes to `Source/videos`.
- ffmpeg has to be installed: on the `PATH`, or named by the `MH_FFMPEG` environment variable. Without ffmpeg the import says so.

`import_video` takes these arguments:

| Argument | Meaning | Default |
| --- | --- | --- |
| `path` | The video, absolute or relative to the project folder. | |
| `frameRate` | 24, 25, 30, 50 or 60. | 30 |
| `maxWidth` | Wider videos are scaled down to this width and keep their shape. | 1280 |
| `quality` | The `-q:v` of ffmpeg, 2 (best, biggest) to 31 (smallest). | 4 |

The reply has `id`, `file` (`videos/<name>.mpg`), `width`, `height`, `frameRate`, `duration`, `hasAudio` and `converted`. The errors are `file_not_found`, `not_video`, `ffmpeg_not_found`, `not_mpeg1` (a `.mpg` that is not MPEG-1), `bad_quality`, `bad_maxWidth` and `ffmpeg failed: ...`.

### Convert by hand

The same conversion on the command line:

```
ffmpeg -i input.mp4 -vf "scale='trunc(min(iw,1280)/2)*2':-2,fps=30" -c:v mpeg1video -q:v 4 -c:a mp2 -b:a 192k -ar 44100 -ac 2 -f mpeg output.mpg
```

- MPEG-1 allows only a few frame rates: 23.976, 24, 25, 29.97, 30, 50, 59.94 and 60. ffmpeg refuses others, which is why the command has `fps=30`.
- `-q:v` goes from 2 (best, biggest) to 31. Start with 4. An MPEG-1 file is several times bigger than an H.264 file that looks the same.
- The sound has to be MP2 at 32, 44.1 or 48 kHz.

### Keep videos small

Every picture is decoded and turned into RGBA on the CPU, in the main thread. A video 1280 pixels wide costs a few milliseconds a frame on a desktop and more in the browser. Use the smallest size that looks right.

## Video on a mesh: VideoPlayer

Select the node of the screen, which needs a mesh, and choose **Create > Video player**. With MCP, call `create_node(kind="videoPlayer", parent=...)` and then `set_video_player`.

| Field | `set_video_player` argument | Meaning | Default |
| --- | --- | --- | --- |
| Clip | `clip` | The `.mpg`, relative to the project folder, for example `videos/intro.mpg`. | |
| Loop | `loop` | Start again at the end. | on |
| Play On Load | `playOnLoad` | Play once the game runs. | on |
| Muted | `muted` | No sound. | off |
| Volume | `volume` | 0 to 1. | |
| Bus | `bus` | `sfx` or `music`. | `sfx` |
| Material | `materialSlot` | Every material of the mesh (`-1`), or the one at that slot. | `-1` |

The reply of `set_video_player` says whether the clip can be read (`readable`) and, when it can, its `width`, `height`, `frameRate`, `duration` and `hasAudio`. The errors are `no_video_player_on_node`, `bad_clip`, `bad_loop`, `bad_playOnLoad`, `bad_muted`, `bad_volume`, `bad_bus` and `bad_material_slot`. Nothing changes on an error.

Things to know:

- The video replaces the albedo, so the surface takes the light like any other surface. It does not glow by itself.
- A material shared with other meshes shows the video on all of them. Give the screen a material of its own.
- The editor shows the first picture and does not play. The **Preview at** slider moves that picture. The game plays the video once the scene runs.
- The video holds, picture and sound, while the game is paused and while its node is inactive.
- The primitive cube of the editor maps its faces with v up, the other way from imported models, so a video (or any texture) on it is upside down. Turn the node, or use an imported quad.

From a behaviour:

```cpp
#include "MostlyHarmless/VideoPlayer.h"

for (const auto& object : node->objects())
{
    if (mh::VideoPlayer* tv = object ? object->asVideoPlayer() : nullptr)
    {
        tv->play();        // pause(), stop(), seek(12.0), setClip("videos/news.mpg")
        if (tv->finished()) { /* reached its end without looping */ }
    }
}
```

## Video in the UI: the video widget

Choose **Create > Video** in the UI editor, or call the MCP tool `ui_create(kind="video", video=...)`.

| Document field | Meaning | Default |
| --- | --- | --- |
| `video` | The `.mpg` file. A document is not saved without it. | |
| `loop` | Start again at the end. | off |
| `autoplay` | Play without being told to. | on |
| `volume` | Volume of the sound. | 1 |
| `muted` | No sound. | |
| `fit` | `stretch`, `contain` or `cover`. | |

The preview in the editor plays the video without sound.

The widget plays by the clock, and only while its canvas updates it. When you hide the widget, pause it too (`stream().pause()`), or its sound runs ahead of its picture.

A behaviour reaches the widget with `dynamic_cast<mh::ui::VideoWidget*>` and then calls `stream()`.

## Video over the game: cutscenes

```cpp
#include "MostlyHarmless/Cutscene.h"

mh::CutsceneOptions options;          // skippable, skipDelay 0.5 s, skipAction "skip", volume,
options.skippable = true;             // bus Music, pauseWorld, background colour
session->cutscene->play("videos/intro.mpg", options, [](bool skipped) {
    // Called from the game's update when it ends, by itself or skipped.
});
```

- The cutscene is drawn over the scene and every canvas. The whole picture shows in the middle of the window, on the background colour.
- With `pauseWorld`, the world and its behaviours stand still while it plays. Session behaviours go on.
- Once `skipDelay` has passed, the player skips it with the `skip` input action if the project has one, Escape, Return, Space, a click, or the A, B or Start button of a gamepad.
- What is pressed while it plays, including the press that skips it, does not reach the input actions of the game. A pause menu does not open on the Escape that skipped the cutscene.

The debug server has two commands for video:

- `cutscene`: play one with `clip`, end it with `stop`, or read its state.
- `video`: list the video players of the scene, or, with `node` and `action`, play, pause, stop or seek one.

## Sound and the clock

With sound, the time of a video is how much of its track has been heard, and the picture follows that time. When the sound runs dry the picture waits.

Without sound, or when the device does not play (a browser page nobody has clicked yet), the video keeps its own time from the frame time.

The sound is 2D on its bus. It goes through a PCM stream (`audio::createPcmStream`, `pushPcm`, `pcmPlayedSeconds`; see `docs/audio.md`): OpenAL on the desktop, Web Audio in the browser.

## Limits

- MPEG-1 only. Its quality and file size are worse than those of newer formats.
- Decoding runs on one thread. A big video on a slow machine falls behind, and the time then waits for the pictures.
- In the browser every file of the game is downloaded and kept in memory at the start, videos included.
- The duration that pl_mpeg reports is the time of the last packet that starts a picture. It is a little short, and very short for tiny files, until the video has played to its end once.
- A video on a material is not self-lit.
