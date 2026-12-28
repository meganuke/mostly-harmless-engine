# Audio

This file covers the audio API of the engine (`mh::audio`, in `MostlyHarmless/Audio.h`), the `Sound` node object, the editor side of sound, and the rule for shipping the OpenAL Soft library with a game.

On the desktop the engine plays sound through OpenAL Soft. A web build has the same API over Web Audio. For how an agent places sounds in a scene, see `guide(topic="sound")`.

## Shipping rule for OpenAL Soft

The engine (`MostlyHarmless.dll`) is MIT. OpenAL Soft is under the GNU Library General Public License, version 2 or later (LGPL). A game made with the engine follows these rules:

- OpenAL Soft is linked dynamically only. Never link it statically into `MostlyHarmless.dll` or into the game.
- Ship the OpenAL Soft library as its own file next to the game executable: `OpenAL32.dll` on Windows, `libopenal.so.1` on Linux, `libopenal.1.dylib` on macOS.
- Ship `LICENSE-OpenAL-Soft.txt` (the OpenAL Soft COPYING file, `licenses/OpenAL-Soft.txt` in the engine) next to it.
- Leave the library replaceable: a player must be able to drop in another OpenAL Soft build with the same name and API.

**File > Build Game** copies the library and the licence file into the package. Do not remove them from it.

## Decoders

| Format | Decoder | Use |
| --- | --- | --- |
| WAV | `dr_wav` (`Engine/third_party/dr_libs/dr_wav.h`) | One-shots and persistent sources load the whole file. Music streams it. |
| OGG Vorbis | `stb_vorbis` (`Engine/third_party/stb/stb_vorbis.c`) | Streamed music. |

## Start, stop and update

| Function | What it does |
| --- | --- |
| `bool init()` | Opens the device. Returns false, and logs, when there is no device. Calling it again does nothing. The calling thread owns the OpenAL context. |
| `void shutdown()` | Releases every audio object. Calling it again does nothing. |
| `bool ready()` | True while the context is live. |
| `bool onAudioThread()` | True on the thread that called `init`. Other threads must not create sources. |
| `void update()` | Call once a frame. It starts the sounds queued from other threads, removes finished one-shots and feeds the music. |
| `int persistentSourceCount()` | Number of persistent sources. |
| `int generatedSourceCount()` | Number of OpenAL sources that exist. |
| `int deferredSourceCount()` | Number of sources still waiting for the audio thread to create them. |

With no device, every call logs or does nothing and the game keeps running.

## Master gain, mute and buses

```cpp
void setMasterGain(float gain);
void setMuted(bool muted);

enum class Bus { Master, Music, Sfx };
void setBusGain(Bus bus, float gain);
float busGain(Bus bus);
```

- `setMasterGain` sets the gain of the listener, so it scales all output.
- `setMuted(true)` sets the listener gain to 0. Mute wins over every bus gain.
- `Bus::Master` is the same value as `setMasterGain`.
- `Bus::Music` is the gain of the music source. A change is heard at once.
- `Bus::Sfx` is applied to each one-shot, 2D or 3D, when the one-shot is created.

## Listener

```cpp
struct ListenerPose {
  vector3 position{0,0,0};
  vector3 forward{0,0,-1};
  vector3 up{0,1,0};
};
void setListener(const ListenerPose& pose);
```

`setListener` sets the position and orientation of the listener in world space. `forward` is the direction the listener looks at.

The game player calls it every unpaused frame with the pose of `scene().camera()`: the world position of the camera node, its −Z column as `forward` and its +Y column as `up`. A game does not need to call it unless it wants a listener that is not the camera.

## One-shots

A one-shot plays a clip once and frees itself.

| Function | Space | Behaviour |
| --- | --- | --- |
| `bool playOneShot(path)` | 2D | For UI and other sounds with no position. No panning by position and no distance attenuation. |
| `bool playOneShot3D(path, worldPos)` | 3D | Plays at a world position. Reference distance 1, maximum distance 50, rolloff 1. It does not loop. |

- Both use the Sfx bus.
- `path` is relative to `contentDir()`, or absolute.
- When the file is missing or audio is not ready, the call logs and returns false.
- Use mono WAV files for 3D sounds. HRTF and distance attenuation work on mono clips.

## Streaming music

```cpp
bool playMusic(const std::string& path, bool loop = true);
void stopMusic();
bool musicPlaying();
```

- There is one music slot. `playMusic` replaces what was playing.
- The format comes from the extension: `.wav` or `.ogg`.
- With `loop` true the music starts again when the file ends.
- Music is always 2D. It is never spatialized and never sent to the reverb.
- A worker thread decodes the file into a queue of PCM chunks and makes no OpenAL calls. `update()`, on the main thread, moves the chunks into about 4 OpenAL buffers of about 32 KB each.

## HRTF

```cpp
bool setHrtfEnabled(bool enabled);
bool hrtfEnabled();
```

- `setHrtfEnabled` uses the `ALC_SOFT_HRTF` extension of OpenAL Soft and resets the device with `alcResetDeviceSOFT`.
- The context survives the reset. The engine applies the listener gain and the reverb slot gain again after it.
- Each attempt logs `ALC_HRTF_STATUS_SOFT`.
- When the extension is missing or the reset fails, the call logs and returns false.

HRTF can also be turned on without code. Put an `alsoft.ini` file next to the OpenAL Soft library, or in the working directory, with:

```ini
[general]
hrtf = true
```

## Reverb

```cpp
bool setReverbEnabled(bool enabled);
bool reverbEnabled();
void setReverbWet(float wet); // 0..1
```

- At `init`, when the device has `ALC_EXT_EFX`, the engine creates one EAX reverb effect (or the standard reverb when EAX reverb is missing) with the generic preset, on one auxiliary slot.
- While reverb is enabled, each new `playOneShot3D` source sends to that slot. Sources that already play do not change.
- `setReverbWet` sets the gain of the slot. The gain is 0 while reverb is disabled.
- Without EFX the engine logs once, `setReverbEnabled` returns false and the other calls do nothing.

## Occlusion parameters

```cpp
void setOcclusionParams(float directGain, float directLF, float sendGain);
```

The engine does not compute occlusion: it casts no rays and looks at no geometry. The game decides the values and passes them. Each value goes from 0 (blocked) to 1 (clear).

| Parameter | Effect |
| --- | --- |
| `directGain` | Gain of the low-pass filter on the direct path (`AL_LOWPASS_GAIN`). |
| `directLF` | High-frequency gain of that filter (`AL_LOWPASS_GAINHF`). 0 is muffled. |
| `sendGain` | Gain of the filter on the reverb send. 0 is no reverb. |

The values are global. They apply to each `playOneShot3D` source created after the call, so set them just before the shot they are for. 2D one-shots and music ignore them.

## Persistent sources

A persistent source is a sound the game keeps and controls: it can loop, pause, move and change volume while it plays. The `Sound` node object is built on it.

```cpp
using SourceId = std::uint32_t; // 0 is invalid

struct SourceDesc {
  std::string clip;            // relative to the content folder
  bool loop = false;
  bool spatial = true;         // 3D or 2D
  float volume = 1.f;
  float pitch = 1.f;
  bool mute = false;
  Bus bus = Bus::Sfx;
  float refDistance = 1.f;
  float maxDistance = 50.f;
};

SourceId createSource(const SourceDesc& desc);
void destroySource(SourceId id);
bool playSource(SourceId id);
void stopSource(SourceId id);
void pauseSource(SourceId id);
void setSourceLoop(SourceId id, bool loop);
void setSourceVolume(SourceId id, float volume);
void setSourcePitch(SourceId id, float pitch);
void setSourceMute(SourceId id, bool mute);
void setSourceSpatial(SourceId id, bool spatial);
void setSourceBus(SourceId id, Bus bus);
void setSourceDistances(SourceId id, float refDistance, float maxDistance);
void setSourcePosition(SourceId id, const vector3& worldPos);
bool sourcePlaying(SourceId id);
```

- A persistent source plays a WAV clip loaded whole into memory. The decoded buffer is cached by clip path until `shutdown()`.
- Each `SourceId` is one OpenAL source. A looping source repeats its buffer with `AL_LOOPING`, which suits ambience and engine sounds.
- A 2D source has no distance attenuation. A 3D source plays at the position given with `setSourcePosition`; the call has no effect on a 2D source.
- The gain of the source is its volume times the gain of its bus. For `Bus::Master` the factor is 1, because the listener already applies the master gain.
- `destroySource` does nothing for id 0 or an unknown id.
- Use mono clips for 3D sources.

### Loudness of a clip

```cpp
float sourceLevel(SourceId id);
float clipLevel(const std::string& path, float seconds);
```

`sourceLevel` returns how loud the clip is at the point the source is playing now: the RMS of a hundredth of a second, from 0 to 1. Speech is around 0.05 to 0.3. It is the loudness of the clip itself, without volume, mute or distance. It is 0 when the source is not playing.

`clipLevel` returns the same value for a clip file at a time from its start, with no source and no device. It is 0 past the end of the clip and for a file that cannot be read.

## PCM streams

A PCM stream plays samples that the caller produces as it goes. The video player uses it for the sound track of a video (see `docs/video.md`).

```cpp
using PcmStreamId = std::uint32_t; // 0 is invalid

PcmStreamId createPcmStream(int channels, int sampleRate, Bus bus = Bus::Music);
void destroyPcmStream(PcmStreamId id);
bool pushPcm(PcmStreamId id, const float* samples, int frames);
double pcmQueuedSeconds(PcmStreamId id);
double pcmPlayedSeconds(PcmStreamId id);
bool pcmLive(PcmStreamId id);
void setPcmPaused(PcmStreamId id, bool paused);
void setPcmVolume(PcmStreamId id, float volume);
void clearPcm(PcmStreamId id);
```

- A stream is 2D and plays on a bus. Call these functions from the main thread only.
- `createPcmStream` takes one or two channels and 8000 to 192000 frames a second.
- `pushPcm` takes interleaved samples from -1 to 1, `frames * channels` of them, and plays them after what was pushed before. The stream starts to sound once a tenth of a second is queued, and again after it runs dry. It returns false for an unknown id or with no device.
- `pcmQueuedSeconds` is the time pushed and not yet heard.
- `pcmPlayedSeconds` is the time heard since the stream was created or last cleared. It does not move while the stream is paused or dry, or while the device does not play (a browser page nobody has clicked yet).
- `pcmLive` says whether what is pushed is heard now. It is false with no device and, in the browser, until the page may play sound.
- `setPcmVolume` takes 0 to 1 and multiplies the bus gain.
- `clearPcm` drops what is queued and sets the played time back to 0. Use it for a seek or a loop.
- Every call with id 0, or with no device, does nothing.

## The Sound node object

A `Sound` is a node object that plays a clip at the position of its node. In a scene file it is an object with `"type": "sound"`. In code, `Scene::createSoundNode` creates a node with one and `Scene::addSound` adds one to a node; `asSound()` returns it from a node object (`NodeObjectKind::Sound`).

### Fields

| Field | Meaning |
| --- | --- |
| `clip` | The WAV file, relative to the content folder, for example `audio/beep.wav`. |
| `clips` | Optional list of variations. See below. |
| `playOnLoad` | Start to play when the scene loads. |
| `loop` | Repeat the clip. |
| `playing` | Whether the sound is meant to be heard. |
| `volume` | Volume of this sound. |
| `pitch` | Pitch of this sound. |
| `mute` | Silence this sound. |
| `spatial` | 3D when true, 2D when false. |
| `bus` | `sfx`, `music` or `master`. |
| `refDistance`, `maxDistance` | Distance attenuation of a 3D sound. |

Volume, pitch and mute can change while the sound plays.

### Variations

- With zero or one entry in `clips`, the sound plays `clip`, and `loop` repeats that one buffer.
- With two or more entries, each `play()` and each Play On Load picks one existing file from the list.
- With `loop` on and two or more entries, the sound picks another file when the clip ends. It does not repeat the clip that just played when the list has another file.
- A missing file is skipped. When every entry is missing, the sound stays silent.
- Volume, pitch, bus and distances belong to the sound, not to each clip.
- The scene file has `clips` only when the list is not empty.

### Lifetime and start

- The sound owns one persistent source. It creates the source when it is attached to a node and destroys it when it is detached, so deleting the node stops the sound.
- `Scene::update` moves a 3D sound to the world position of its node every frame.
- `setPlaying` before the sound is attached only stores the intent. It does not start the source.
- After attach, the start waits for the first update that sets the world position. A 3D sound never starts at the origin and then jumps.
- `playOnLoad: true` starts the sound when the scene loads even when `playing` was saved as false. After that, `playing` says whether the source is meant to be heard.
- `Sound::setAutoPlay(false)` keeps every sound of the process from starting by itself: neither `playOnLoad` nor `playing` starts one, and `playing` stays as the scene has it until the sound is played. `play()` and `setPlaying(true)` start it as always. It is on unless set; the editor turns it off.
- `sounding()` says whether the sound's source is sounding now.

## The editor

- **Create > Sound** adds a node with a `Sound`. The MCP equivalent is `create_node(kind="sound")`, then `set_sound`.
- A sound is silent in the editor until it is played by hand: a scene that is opened plays nothing, and neither does a sound that is created or brought back by undo. What plays one is the Play button of the Inspector, the Playing box turned on, and `set_sound(playing=true)`.
- The Inspector shows the fields and has Play, Stop and Pause buttons to preview the sound. Playing and Play On Load are saved as they are set: either starts the sound when the game loads the scene.
- **Add Clip** in the Inspector builds the `clips` list under the single clip. Each row is a clip combo and a Remove button.
- **Asset Library > Import Audio** copies a `.wav` or `.ogg` file into the `audio/` folder of the project. The clip path is `audio/<name>.wav` or `audio/<name>.ogg`. The original is kept in `Source/audio/`.
- The clip combo of a Sound and each variation combo list `.wav` files only. An `.ogg` path already stored on a node stays in the file and does not play. Use `.ogg` for music with `playMusic`.
- Rename and delete in the library remove the library entry and leave the files on disk. Reimport copies the archived source back over the clip.
- Sounds are saved and loaded with the scene.

`set_sound` takes the node `name` and any of `clip`, `volume`, `loop`, `spatial`, `playing`, `playOnLoad`, `mute`, `pitch`, `bus` (`sfx`, `music` or `master`), `refDistance` and `maxDistance`.

## What the game player does

- The player plays nothing by itself. A sound is heard because a `Sound` node has Play On Load, or because game code calls `playOneShot`, `playOneShot3D`, `playMusic` or the source functions.
- The player updates the listener from the camera every unpaused frame.
- The pause menu has no sound controls. A game that wants them calls `setMuted`, `setMasterGain` or `setBusGain` from its own UI.
