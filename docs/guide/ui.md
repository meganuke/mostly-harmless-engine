# Build a UI

This topic covers how to build a game UI through MCP: which document to edit, the steps to assemble a screen, the widget tools and their fields, atlases, UI prefabs and how the game shows a document.

The UI is a document. It is not a scene node and it is not an ImGui panel.

## Choose the document

Decide which document the request is about, and say so when there is doubt.

- The scene's HUD is usually already open (`ui/scene_hud.json`, or the scene's `uiFile`). `ui_list_widgets` shows it. If it returns `ui_document_required`, no document is open.
- A separate menu, such as the pause menu, is another file (`ui/pause.json`). The game instantiates it from a behaviour, by prefab id. Saving that file does not attach it to the scene.
- `ui_new` opens a new document without a path and replaces the one that was open. If the open one is dirty, the reply is `ui_document_dirty`: save first with `ui_save`. `ui_new` has no `force` argument.
- `ui_open` opens a JSON file by a path that is absolute or relative to Content, for example `ui/pause.json`. The same dirty-document rule applies.

## Steps to build a screen

1. Call `ui_set_doc` to set the document's settings (see "Document settings").
2. Add atlases if the screen needs art (see "Atlases").
3. Call `ui_create` for each widget (see "Create widgets").
4. Call `ui_set` to adjust each widget.
5. Call `ui_save`. Without a previous path, `path` is required. A typical path is `ui/name.json`, under Content.

## Document settings

`ui_set_doc` sets these fields:

| Field | Meaning |
| --- | --- |
| `name` | The document's name. |
| `referenceHeight` | The height the layout is designed for. The sample document uses 720. |
| `modal` | The document keeps the pointer. |
| `clipping` | Clips the document to its rect. |
| `dragThreshold` | The distance before a press becomes a drag. |
| `tooltipDelay` | The delay before a hover tip shows. |
| `tooltipAtlas`, `tooltipSprite` | The box behind the hover tip: a sprite of one of the document's atlases, sliced and tinted dark. With both empty, the tip is text alone. |

- A modal canvas, or a text field with focus, turns the gameplay actions off.
- Do not turn `clipping` on in a document whose rect is still zero. With clipping on and a size that is not positive, nothing is drawn and nothing can be pressed.
- `ui_set_doc` has no arguments for the centre or the size of the clip rect.

## Atlases

| Tool | What it does |
| --- | --- |
| `ui_list_atlases` | Lists the atlases and sprite regions of the open document. |
| `ui_create_atlas` | Creates a blank sheet. `width` and `height` default to 2048. |
| `ui_atlas_set` | Changes the image (`image`) or the id (`newId`) of an atlas. |
| `ui_atlas_set_sprite` | Creates or edits a region. `x`, `y`, `w`, `h` are in pixels from the top-left corner of the image. 9-slice borders are `border`, or `borderL`, `borderR`, `borderT`, `borderB`. |
| `ui_atlas_delete_sprite` | Deletes the region. References to it are left dangling. |

## Create widgets

`ui_create` takes `kind`: `sprite`, `button`, `toggle`, `slider`, `label`, `scrollview`, `input`, `puppet`, `video` or `group`. You can pass `id`, `parentId`, `x`, `y`, `w`, `h` and `text`, and the anchor and layout fields of `ui_set`. A UI document must be open.

- `group` draws nothing and is never picked. It holds other widgets: give it a `layout` to arrange them, and move or hide it to move or hide them all.

- `textKey` is for labels only. On another kind it returns `text_key_label_only`. A malformed key returns `bad_locale_key`. See `guide(topic="localization")`.
- `puppet` is a 2D character from a `.mhpuppet` file: give it `puppet`, the file, and optionally `expression`. See `guide(topic="characters")`.
- `video` plays a `.mpg` file. Its fields are `video`, `loop`, `autoplay`, `volume`, `muted` and `fit`. On another kind they return `video_fields_video_only`. See `guide(topic="video")`.

## Edit widgets

| Tool | What it does |
| --- | --- |
| `ui_list_widgets` | Lists the widgets of the open document. |
| `ui_set` | Sets fields of one widget by `id`. |
| `ui_get` | Reads one widget. An empty id reads the UI selection. |
| `ui_select` | Selects a widget. An empty id clears the UI selection. |
| `ui_delete` | Deletes a widget. An empty id deletes the UI selection. |

### Coordinates and anchors

- The origin is at the bottom left, with Y up.
- `x` and `y` are local to the parent. On a root widget they are canvas coordinates.
- An anchor snaps a widget to its parent's rectangle, or to the canvas when it has no parent. An anchored widget follows when the window or its parent changes size, so use anchors in place of fixed positions for anything that must hold to an edge or stay centred.
- Values of `anchor`: `none`, `center`, `left`, `right`, `top`, `bottom`, `tl`, `tr`, `bl`, `br`, `fill`, `stretchTop`, `stretchBottom`, `stretchLeft`, `stretchRight`. Another value answers `bad_anchor`.
  - `fill` takes the parent's size.
  - `stretchTop` and `stretchBottom` take the parent's width and hold to that side: a title bar, a status bar. `stretchLeft` and `stretchRight` take its height: a side bar.
- Offsets go in `anchorOffsetX` and `anchorOffsetY`, or in `anchorOffset` as a pair.
- `anchorMargin` `[left, bottom, right, top]` is what `fill` and the stretch anchors leave free at each side.

### Layout

A widget with a `layout` arranges its children, so their positions need not be worked out by hand:

| Field | Values | Notes |
| --- | --- | --- |
| `layout` | `none`, `row`, `column`, `grid` | A row goes from the left, a column from the top, a grid in rows from the top left. |
| `layoutSpacing` | number | The gap between children. |
| `layoutPadding` | `[left, bottom, right, top]` | The room at the widget's edges. |
| `layoutAlign` | `start`, `center`, `end`, `stretch` | Across a row (`start` is the top) or a column (`start` is the left), or inside a grid cell. `stretch` gives the child the whole of it. |
| `layoutColumns` | 1 to 64 | Grid: cells in a row. Every cell is as large as the largest child. |
| `layoutFit` | bool | The widget takes the size its children need. |

- The children placed are the visible ones that have no anchor, in the order they were created. A child with an anchor is anchored to the widget instead: a background with `fill`, a close button with `tr`.
- The layout sets those children's `x` and `y`: do not set them yourself.
- The game arranges again by itself when a child is added, removed, hidden, shown or resized.
- A menu: a `group` with `anchor` `center`, `layout` `column`, `layoutSpacing`, `layoutAlign` `stretch` and `layoutFit` true, and the buttons created with it as `parentId`.
- A HUD bar: a `group` with `anchor` `stretchTop`, `layout` `row` and `layoutPadding`.

```json
{"kind": "group", "id": "menu", "anchor": "center", "layout": "column",
 "layoutSpacing": 12, "layoutAlign": "stretch", "layoutFit": true}
```

### Depth

`depth` is absolute. A higher number wins the pick.

A ScrollView must be below the buttons it carries on top: a drag that starts on a button does not move the scroll.

## Fields by widget type

### Common fields

`visible`, `enabled`, `alpha`, `depth`, `color` as `[r, g, b, a]`, `raycastTarget`, `tooltip`, `tooltipKey`, `parentId`, `uiFx`, `uiFxColor`, and the anchor and layout fields above.

### Sprite, button and toggle

- `atlas` and `sprite` choose the art.
- `spriteType` is `simple`, `sliced`, `tiled` or `filled`.
- With `filled`: `fillAmount` from 0 to 1, `fillDirection` (`horizontal`, `vertical`, `radial90`, `radial180`, `radial360`) and `fillInvert`.

### Button

Fields: `normalColor`, `hoverColor`, `pressedColor`, `disabledColor`, `hoverSprite`, `pressedSprite`, `disabledSprite`, `onClick`.

`onClick` is an ActionMap id. Setting the string does not create the code:

- A new id does nothing until a behaviour registers it.
- The pause menu binds `resume` and `quit`.
- The player already binds `new_game`, `play` and `exit`.
- The document of the start-up scene copies the id when it is created, before the session scripts run. `registerGameBehaviours` can add more ids with `mh::ui::setStartupActionBinder`. The player calls that binder before the load, and the session script can replace the callback.

A click that loads a scene must not load it inside the callback: that would replace the document that is processing the click. The callback notes the requested scene and a behaviour loads it on the next frame.

### Toggle

`value` is the bool. Other fields: `onColor`, `offColor`, `onSprite`, `offSprite`, `group`, `onChanged`.

### Slider

- The value is `sliderValue`, from 0 to 1. `value` is not the slider: `value` is the toggle's bool.
- Other fields: `trackColor`, `fillColor`, `atlas`, `sprite`.
- Without a valid sprite the bar is not drawn. An opaque tile is enough, such as the `"a"` sprite of the pause menu's atlas.
- With a thumb, the centre of the knob sits at the value times the width, and half of the knob sticks out at each end. That half also receives the click. Without a thumb, the hit area is the bar.

### Label

| Field | Meaning |
| --- | --- |
| `text` | The text. |
| `textKey` | A key into the language files. See `guide(topic="localization")`. |
| `font`, `fontSize` | The font and its size. |
| `align` | `left`, `center` or `right`. |
| `effect` | `none`, `shadow` or `outline`. |
| `effectColor`, `effectDistance` | The colour and the offset of the effect. |
| `maxWidth` | The wrap width. 0 is a single line. |

- The face font is `ui/fonts/DejaVuSans.ttf`. The BMFont is `ui/fonts/default`.
- FreeType text is shaped with HarfBuzz. The face is rasterised at `fontSize` times the window height divided by the reference height. `setScreen` rebuilds the face when the height changes, so the text stays at one texel per pixel. The BMFont stays in its bitmap.
- A label is created with `raycastTarget` false.

### Input

An input is a single line. Enter submits. There is no line break.

Fields: `text`, `placeholder`, `placeholderKey`, `font`, `fontSize`, `align`, `characterLimit` (0 is no limit), `onSubmit`.

### ScrollView

- A ScrollView draws no vertices.
- `movement` or `scrollMovement` is `vertical`, `horizontal` or `both`.
- `restrictWithin` defaults to true.
- The content that moves is the direct children. A single root child under the ScrollView works best.

## Colour effects (`uiFx`)

`uiFx` in `ui_set` replaces up to three colour effects. Each entry is `{name, amount, speed}`.

- Names: `none`, `fade`, `hue`, `hit`, `negative`, `greyscale`, `posterize`, `flicker`, `contrast`, `alphaCutoff`, `alphaRound`, `changeColor`.
- `none` empties that slot. An empty list removes all of them and leaves the tint as it was.
- `amount` goes from 0 to 1 and `speed` from 0 to 8.
- `uiFxColor` is the shared tint `[r, g, b]`. When it is not given, the tint stays.
- A name outside the list returns `bad_ui_fx` and the widget does not change. This includes `outline`, `glow`, `blur`, `wave` and any other effect that moves the UV or reads a neighbouring texel. A malformed tint returns `bad_ui_fx_color`.
- The JSON omits `uiFx` when no effect is live, and omits `uiFxColor` when it is white or there is no effect.
- The effects are applied to the sampled texel, in screen colour, before the widget's tint. There is no inverse tonemap.
- On a label, `effect`, `effectColor` and `effectDistance` remain the glyph offset effect.
- `ui_get` returns `uiFx` and `uiFxColor`.

## Tweens

`tweens` in `ui_set` replaces the whole list. Each entry has:

| Field | Values |
| --- | --- |
| `property` | `position`, `alpha`, `scale` |
| `style` | `once`, `loop`, `pingpong` |
| `ease` | `linear`, `easeIn`, `easeOut`, `easeInOut`, `bounceIn`, `bounceOut`, `bounceInOut` |
| `duration` | Seconds |
| `from`, `to` or `fromX`, `fromY`, `toX`, `toY` | The end values, depending on the property |
| `playOnStart` | Default true |

- `once` publishes `finished` when it ends.
- A `scale` tween scales the drawing around the centre of the widget. Clipping and clicks use that rectangle.

## UI prefabs

- `save_ui_prefab` saves a widget and its subtree as a UI prefab, to reuse a piece. It takes the widget `id`, or the UI selection when the id is empty.
- `instantiate_prefab` of a UI prefab requires an open document.
- The atlas image is saved relative to `prefabs/`. A bare name such as `ui_white.png`, which in the document points at the file in `ui/`, becomes `../ui/ui_white.png`. A prefab that says `ui_white.png` also looks for that file in `ui/`.

## How the game shows a document

The game shows a document in two ways:

- The scene loads its own document by `uiFile` when it is entered, and the canvas takes the `modal` setting of that document. If the file is missing or does not open, the previous modal setting is kept.
- A behaviour instantiates a UI prefab that is listed in `project.json`.

Through MCP you can save the document, create the UI prefab and give a scene its own document:

- `set_scene_settings` with `uiFile` (for example `"ui/faces_hud.json"`, from the project's folder) gives the open scene a UI document of its own. A new scene starts on the shared `ui/scene_hud.json`.
- A file that does not exist starts empty and is written when the scene is saved.
- `uiFile` is done alone: the call does nothing else. The `ui_*` tools work on that document after it. A bad value returns `bad_ui_file`.

Instantiating a UI prefab in the game needs a behaviour. If the user wants to see a screen inside the game and it is not the scene's document, say so, and do not edit the JSON by hand.
