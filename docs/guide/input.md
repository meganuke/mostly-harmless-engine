# Input

This file covers the project's input actions: the MCP tools that edit `input.json`, the binding names for keyboard, mouse and gamepad, the mouse wheel, and how menus are navigated.

## Tools

- `list_input_actions` lists the actions of the project's input map.
- `set_input_action` creates or edits one action and saves `input.json`, the same way as the Input tab of Project Settings. A name that exists is edited, and the fields left out keep their value. A new name is created.
- `remove_input_action` removes one action and saves. It cannot remove the last action (`last_action`).

## Fields of `set_input_action`

| Field | Meaning |
| --- | --- |
| `name` | The action to create or edit. |
| `newName` | Renames an existing action. |
| `type` | `button` or `axis`. |
| `context` | `gameplay` or `menu`. Gameplay actions are off while the UI has the pointer or the keyboard. Menu actions keep working with a text field open. |
| `yieldToText` | The action yields while text is being typed. |
| `bindings` | Bindings of a button action. |
| `positive`, `negative` | Key lists of an axis action. An axis uses these, not `bindings`. |
| `gamepad` | Analog gamepad axes of an axis action. |
| `gamepadPositive`, `gamepadNegative` | Gamepad names, as a button's, that push an axis action to +1 or -1. |

A new button with no bindings receives `Space`.

## Keyboard and mouse bindings

Button bindings are written as `["Space"]` or as `[{"key": "Space"}, {"mouse": "left"}]`.

- Mouse names: `left`, `right`, `middle`.
- Key names: SDL scancode names (`Escape`, `Space`, `F11`, `A`).

## Gamepad bindings

Any connected gamepad drives every action. The names are SDL's.

A button action accepts `{"gamepad": name}` in `bindings`. The names are:

- Buttons: `a`, `b`, `x`, `y`, `back`, `guide`, `start`, `leftstick`, `rightstick`, `leftshoulder`, `rightshoulder`, `dpup`, `dpdown`, `dpleft`, `dpright`.
- Triggers: `lefttrigger` and `righttrigger`. They count once pressed past half.
- A stick pushed one way: `leftx+`, `leftx-`, `lefty+`, `lefty-`, `rightx+`, `rightx-`, `righty+`, `righty-`.

An axis action accepts:

- `gamepad`: its analog axes, `leftx`, `lefty`, `rightx`, `righty`, `lefttrigger`, `righttrigger`. A `-` in front inverts the axis. Up and right are positive. The dead zone is 0.2.
- `gamepadPositive` and `gamepadNegative`: names like those of a button, which take the axis to +1 or -1.

The value of the axis is that of the binding farthest from rest.

Each list holds up to 8 names. An unknown name answers `gamepad_invalid`. Gamepad lists on a button action answer `axis_gamepad`.

Examples:

```
set_input_action(name="moveY", gamepad=["lefty"])
set_input_action(name="jump", bindings=[{"key": "Space"}, {"gamepad": "a"}])
```

## Mouse wheel

The wheel is not part of `input.json`. A behaviour reads it from the device, through `session.device` or the `Input*` of the creation context.

- `Input::mouseWheelY()` is the turn of the wheel in this frame. Positive is away from the user. One whole notch on Windows is close to 1. Several events in the same frame are added up.
- `mouseWheelX()` is the horizontal turn. Positive is to the right.
- The next frame the value is back to 0.
- The UI does not consume this value.

## Menu navigation

Menus (a canvas with `modal`) are navigated without any action: the D-pad, the left stick and the arrow keys move the selection, and A or Enter presses.

The selection goes through the buttons, toggles and sliders that are active and visible. On a slider, left and right move its value.

To close a menu with the gamepad, add the button (for example `start` or `b`) to the action that closes it.

## Limits

- A project has at most 100 actions. Action 101 answers `too_many_actions` and is not written. In the editor, Add is disabled at 100. An `input.json` with more than 100 keeps the first 100.
- The last action cannot be removed (`last_action`).

## Input actions and UI buttons

An input action is not the `onClick` of a UI button. The `onClick` is an id that a behaviour binds in code. An input action is a key or an axis that the behaviour reads.

## Packaged games

A packaged game keeps reading the `input.json` that was left in `Build/Windows` until the user builds the game again.
