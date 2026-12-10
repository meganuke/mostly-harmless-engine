# Game window

This file covers how a behaviour changes the game's window while the game runs: resolution, full screen, and saving the choice for the next start. It is meant for an options menu.

A behaviour reaches the window through `session->window` (`MostlyHarmless/Window.h`).

```cpp
#include "MostlyHarmless/Config.h"
#include "MostlyHarmless/Window.h"

if (mh::Window* window = m_session->window)
{
    window->setResolution(1920, 1080);
    window->setFullscreen(true);
    mh::savePlayerWindow(window->windowedWidth(), window->windowedHeight(), window->fullscreen());
}
```

The `Session*` arrives in the behaviour's creation context (`ctx.session`), the same as for `session->cutscene`.

## Resolution

`setResolution(width, height)` sets the size of the window when it is not full screen, and centres it again. It returns false if the size is not positive.

## Full screen

`setFullscreen(bool)` switches to borderless full screen at the desktop's resolution, or back to a window.

- There is no exclusive full screen: the monitor's mode is not changed.
- In full screen the image always measures what the desktop measures.
- A `setResolution` made in full screen is kept for when the window is a window again.

## Reading the state

These fill the menu:

- `fullscreen()`
- `windowedWidth()` and `windowedHeight()`
- `desktopSize(width, height)`: the resolution of the screen the window is on.

## When the change takes effect

The change arrives like the event of dragging the window's border. The renderer and the camera adjust on the next frame, and `width()` and `height()` return the new value from then on.

## Saving the choice

`mh::savePlayerWindow(width, height, fullscreen)` (`Config.h`) writes those three values into `engine.json`, next to the executable, without touching the rest of the file, so that the next start opens the same way.

- It is not called automatically.
- It returns false if the file cannot be written.
- In a packaged game `engine.json` wins over the project. When a project runs with the engine's player, the project's graphics settings win and what was saved has no visible effect.

## Where it does not apply

- `session->window` is null in the editor's play mode, because the window is the editor's. Check the pointer.
- In the web build the two functions return false and the canvas keeps the project's resolution.
