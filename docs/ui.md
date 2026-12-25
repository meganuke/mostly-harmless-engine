# UI documents

A UI screen is a JSON document (`mh::ui::Document`) with its atlases and its widgets. This file covers the document format, each widget type, fonts, anchors, the widget hierarchy, clipping, scroll views, tooltips, tweens, and the atlas maker of the editor.

UI screens live under `Content/ui/*.json`. To build a UI through MCP, see `guide(topic="ui")`.

## Document format

### Root keys

| Key | Default | Meaning |
|---|---|---|
| `name` | | The document's name |
| `kind` | empty | Empty for a normal document. `"ui"` for a prefab file that holds a subtree of widgets. |
| `referenceHeight` | 720 | The canvas height that widget coordinates are authored for |
| `modal` | `false` | A modal canvas owns the pointer and takes pad and keyboard navigation |
| `dragThreshold` | 8 | Pointer travel before a press becomes a drag |
| `tooltipDelay` | 0.5 | See [Tooltips](#tooltips) |
| `tooltipAtlas`, `tooltipSprite` | empty | See [Tooltips](#tooltips) |
| `clipping`, `clipOcclude`, `clipCenter`, `clipSize`, `clipOffset` | off | See [Clipping](#clipping) |
| `atlases` | | Array of atlases |
| `widgets` | | Array of widgets |

### Atlases

Atlases are inline in each document, in `atlases[]`. There are no standalone `.atlas` files.

- An atlas (`DocumentAtlas`) has `id`, `image` and `sprites[]`. `image` is a path beside the JSON, or one the resource resolver finds.
- With `graphics.compressedUiSheets` set to `true` in `project.json`, the game loads `<image>.bc7s.dds` in place of the image when that file is there and was made from the image, or the image is gone: a quarter of the video memory. It is off by default, and the editor always shows the image. The sprites' rectangles stay in the image's pixels even when the copy is smaller than the image.
- A sprite (`SpriteData`) has `name`, `x`, `y`, `w`, `h` and `borderL`, `borderR`, `borderT`, `borderB`. The rectangle is in image pixels from the top-left corner. The borders are for 9-slice.

UVs are not stored. They are derived at run time from the integer rectangle (`spriteUv`), with `v = 0` at the top row of the image.

The atlas texture is uploaded with clamp-to-edge and linear filtering, without mipmaps (`GpuSamplerMode::ClampLinear`). Transparent padding around a sprite therefore does not wash into it. World textures stay repeat with mipmaps.

The UI is drawn after tonemapping, with premultiplied alpha. UI colors are not inverse-tonemapped.

### Widget types

| `type` | Class | What it is |
|---|---|---|
| `sprite` | `SpriteWidget` | An atlas sprite |
| `button` | `Button` | A sprite that reacts to hover, press and click |
| `toggle` | `Toggle` | An on/off sprite |
| `slider` | `Slider` | A bar with a value from 0 to 1 |
| `label` | `Label` | Text |
| `input` | `TextInput` | A single-line text field |
| `scrollview` | `ScrollView` | A drag surface that moves other widgets |
| `puppet` | | A `.mhpuppet` character. `puppet` is its path from the project folder, and `expression` the expression it starts with. |
| `video` | `VideoWidget` | A `.mpg` video |
| `group` | `Group` | Nothing drawn and never picked: it holds other widgets, lays them out and moves them together |

### Keys every widget has

| Key | Default | Meaning |
|---|---|---|
| `id` | | Unique id in the document |
| `type` | | One of the types above |
| `parentId` | empty | See [Hierarchy](#hierarchy) |
| `depth` | 0 | Draw and pick order |
| `x`, `y` | 0 | Position. Y is up and the origin is the bottom-left. |
| `w`, `h` | 100 | Size |
| `alpha` | 1 | |
| `color` | white | Tint |
| `visible` | `true` | |
| `raycastTarget` | `true` | Whether the pointer hits it. Labels default to `false`. |
| `enabled` | `true` | See [Button](#button) |
| `anchor`, `anchorOffsetX`, `anchorOffsetY`, `anchorMargin` | none | See [Anchors](#anchors) |
| `layout`, `layoutSpacing`, `layoutPadding`, `layoutAlign`, `layoutColumns`, `layoutFit` | none | See [Layout](#layout) |
| `tooltip`, `tooltipKey` | empty | See [Tooltips](#tooltips) |
| `tweens` | | See [Tweens](#tweens) |
| `uiFx`, `uiFxColor` | | See [Color effects](#color-effects) |

`sprite`, `button` and `toggle` store an `atlas` id, a `sprite` name and a `spriteType`. `slider` stores `atlas` and `sprite`. `label` and `input` use a font and no atlas. A `group` stores nothing of its own.

## Sprite

### Sprite types

`spriteType` selects how the sprite fills the widget rectangle.

| `spriteType` | Geometry | Notes |
|---|---|---|
| `simple` | 1 quad with the outer UV | The default. A missing sprite name uses the UV of the whole atlas. |
| `sliced` | Up to 9 quads from `borderL/R/T/B` | 9-slice. |
| `tiled` | A grid of quads that use the inner UV only | The borders shrink the tile motif; there is no 9-slice frame. Partial tiles at the edge are cut in both vertices and UV, so the UV stays inside the sprite. |
| `filled` | 1 quad, or up to 4 for a radial sweep | See below. |

Limits of `tiled`:

- A tile smaller than 2 px on an axis draws nothing.
- A density above about 16000 quads draws nothing.

Keys of `filled`, written to JSON only when `spriteType` is `filled`:

| Key | Default | Meaning |
|---|---|---|
| `fillAmount` | 1 | 0 to 1. Below about 0.001 nothing is drawn. |
| `fillDirection` | `horizontal` | `horizontal`, `vertical`, `radial90`, `radial180` or `radial360` |
| `fillInvert` | `false` | Reverses the direction or the sweep |

A radial fill sweeps clockwise from the bottom. `radial90` starts from the bottom-left. A filled sprite cannot also be sliced.

### Flip

`flip` is `none`, `horizontal`, `vertical` or `both`. It mirrors the sprite's UV on every sprite type. The widget rectangle stays where it is. The key is omitted from JSON when it is `none`.

## Button

A button has `onClick`, the id of an action in the `ActionMap`, and three tint colors: `normalColor`, `hoverColor` and `pressedColor`.

### State sprites

A button can also swap its atlas sprite per state. All of these keys are optional:

| Key | Meaning |
|---|---|
| `hoverSprite`, `pressedSprite`, `disabledSprite` | Atlas sprite names. An empty name keeps the normal `sprite`. |
| `disabledColor` | Tint while `enabled` is false. The default is gray. |
| `enabled` | Default `true`. When false, the canvas skips hover, press and click, and the button shows its disabled sprite and color. |

With empty state names the button keeps its base sprite and only changes tint, so a document needs no extra art.

A state name that is not in the atlas keeps the normal sprite.

The button picks its look in this order: disabled, pressed, hover, normal.

### Enabling and disabling at run time

Call `Widget::setEnabled(false)` instead of writing the `enabled` member. It clears the canvas hover and press for that widget (so a drag in progress stops), drops the button's hover and pressed flags, and applies the disabled sprite and color immediately, not on the next pointer event.

## Toggle

| Key | Meaning |
|---|---|
| `value` | The initial state (bool) |
| `onColor`, `offColor` | Tints for each state |
| `onSprite`, `offSprite` | Optional sprites for each state. Empty names leave colors only, on the normal sprite. |
| `group` | Toggles with the same group name belong together |
| `onChanged` | The id of an action that takes a bool |

## Slider

A slider uses the same `atlas` and `sprite` as a button. The track and the fill both sample the named sprite, tinted with `trackColor` and `fillColor`. The fill width scales with the value (0 to 1) and its UV stays the full sprite rectangle. `spriteType` does not apply.

| Key | Default | Meaning |
|---|---|---|
| `sliderValue` | 0 | The initial value, 0 to 1. A float `value` is read when `sliderValue` is absent. |
| `trackColor`, `fillColor` | | Tints |
| `thumb` | empty | A sprite of the same atlas for the knob. Empty: no knob, and the key is omitted from JSON. |
| `thumbSize` | 0 | The knob's width and height in widget pixels. 0 uses the bar height. |
| `thumbColor` | white | Knob tint |
| `onChanged` | | The id of an action that takes a float |

The knob's centre sits at `value * width`, so half the knob hangs past each end of the bar, and that half takes the click too. Without a knob the bar is the only hit area. A drag maps the pointer's X along the bar width.

**A slider needs a valid sprite.** With an empty or missing `sprite` nothing is drawn. This differs from a sprite widget, which falls back to the whole atlas. Use a white opaque tile.

## Label

A label draws text with `mh::ui::Font`, in the same batches as sprites.

| Key | Default | Meaning |
|---|---|---|
| `text` | | The text |
| `textKey` | empty | A localization key. See [Localization](#localization). |
| `font` | | A path relative to the content folder, ending in `.fnt`, `.ttf` or `.otf`. A bare id tries a face first and then a BMFont. |
| `fontSize` | 28 | |
| `align` | `left` | `left`, `center` or `right` |
| `effect` | `none` | `none`, `shadow` or `outline` |
| `effectColor` | black | |
| `effectDistance` | 1 | |
| `maxWidth` | 0 | 0 is a single line. Above 0 the text wraps by words. |

The effect is drawn with extra quads. An outline uses 8 offsets; it is not a stroked glyph.

## Fonts

There are two kinds of font:

- **BMFont.** An AngelCode text `.fnt` with one page PNG. One glyph per codepoint. The page stays at its baked size.
- **FreeType.** A `.ttf` or `.otf`, drawn into a dynamic glyph atlas. Text is shaped with HarfBuzz.

The engine ships `Content/ui/fonts/default` (BMFont) and `DejaVuSans.ttf`. See the README and LICENSE in that folder. The bitmap font `ui/fonts/default` is ASCII only: translated text needs a `.ttf`.

### Text handling

- Text is UTF-8 in labels, in measuring and in the caret.
- FreeType words are shaped with HarfBuzz. A wrap does not shape across words.
- The caret is a byte index into the UTF-8 text. Inside a ligature it snaps to the start of the cluster, and a click on the right half jumps to the next cluster.
- A missing BMFont glyph is not drawn and advances half an em.
- A FreeType glyph that fails to rasterize is not drawn and keeps its HarfBuzz advance.

### FreeType sizes and the glyph atlas

- A face font is cached as `path#px`, where `px` is the font size in canvas units.
- The raster size is `round(px * screenHeight / referenceHeight)`. It is applied at load, and again from `Canvas::setScreen` when the screen height or the reference height changes.
- The dynamic atlas grows up to 4096 × 4096. When it grows, or when the raster size changes, labels and text inputs rebuild their UVs.

## Text input

`type: "input"` is a single-line editable field. Its class is `mh::ui::TextInput`, not `Input`, so that it does not clash with `mh::Input`.

| Key | Meaning |
|---|---|
| `text` | Initial value |
| `font`, `fontSize`, `align` | As a label |
| `characterLimit` | Maximum UTF-8 bytes. 0 or absent is unlimited. |
| `placeholder` | Shown when the field is empty and not focused |
| `placeholderKey` | A localization key for the placeholder |
| `onSubmit` | The id of an action with no argument. Enter submits. It never inserts a new line. |

### Focus and editing

The canvas owns one focused widget.

- A left click on a focusable widget focuses it. A left click elsewhere, or Escape, removes the focus.
- While a field is focused, SDL text input is on (`BaseGame::wantsTextInput`).
- The whole text is selected on focus, so the first edit replaces it.
- Printable characters insert. Backspace and Delete remove. Left and Right move the caret. A click sets the caret from the pointer's X.
- The caret is drawn by the widget itself, so it clips and scrolls with the field.

While a text field is focused, gameplay actions go quiet, so typing does not move the player. This holds even when the canvas is not modal.

### Limits of the text input

There is no clipboard, no IME composition UI, no visible selection or drag-select, no password mode, no multi-line field, and no validation rules.

## Navigation with a pad or the keyboard

On the front modal canvas, the d-pad, the left stick (repeating while held) and the arrow keys move a selection between the enabled, visible buttons, toggles and sliders (`Widget::acceptsNavigation`).

- A move goes to the nearest widget in that direction. The first move picks the top-left one.
- A or Return presses the selection: down while held, click on release.
- Left and right move a selected slider by 0.1.
- The selection is shown as the widget's hover look.
- Moving the mouse or pressing its button hands control back to the pointer.
- Nothing moves while a text input is focused.

`Canvas::setNavigationSelected(widget)` places the selection and `navigationSelected()` reads it.

A canvas that is not modal, such as a HUD, does not take the pad.

## Localization

A label's `textKey`, an input's `placeholderKey` and any widget's `tooltipKey` name a key in `locale/<language>.json` (see `ARCHITECTURE.md`, Localization).

- The widget shows that key's text in the current language and follows a language switch on the next frame.
- When no language has the key, the widget shows `text`, `placeholder` or `tooltip`.
- The keys are written to JSON only when set.
- `validateDocument` refuses a key that has characters other than letters, digits, `.`, `_` and `-`.

In code: `Label::setTextKey`, `TextInput::setPlaceholderKey` and `Widget::tooltipText`. `setText` and `setPlaceholder` drop the key.

## Video widget

A widget of type `video` (`UiVideo.h`, `ui::VideoWidget`) plays a `.mpg`. See `docs/video.md`. It uses no atlas and no font. A document is not valid without its `video`.

| Key | Default | Meaning |
|---|---|---|
| `video` | | The `.mpg`, as a path from the project folder |
| `loop` | `false` | |
| `autoplay` | `true` | |
| `volume` | 1 | 0 to 1 |
| `muted` | `false` | |
| `fit` | `contain` | `stretch` fills the widget, `contain` keeps the picture whole in the middle, `cover` fills the widget and cuts the picture |

The video advances by the clock, and only while its canvas updates it. `stream()` gives a behaviour play, pause, seek and finished. The editor's preview plays it muted.

## Anchors

An anchor (`mh::ui::Anchor`) pins a widget to a side, a corner or the centre of what holds it, with a pixel offset, or stretches it along it. A root widget (an empty `parentId`) is anchored to the **canvas**, and a widget with a parent to its **parent's rectangle**.

| Key | Values |
|---|---|
| `anchor` | `none`, `center`, `left`, `right`, `top`, `bottom`, `tl`, `tr`, `bl`, `br`, `fill`, `stretchTop`, `stretchBottom`, `stretchLeft`, `stretchRight` |
| `anchorOffsetX`, `anchorOffsetY` | Offset in canvas units |
| `anchorMargin` | `[left, bottom, right, top]`: what `fill` and the stretch anchors leave free at each side. Omitted when all are 0. |

What each value does (Y is up, the origin is the bottom-left; "the parent" is the canvas for a root):

| Anchor | Result |
|---|---|
| `none` | `x`, `y`, `w`, `h` as authored |
| `center` | The widget's centre at the parent's centre plus the offset |
| `tl`, `tr`, `bl`, `br` | The matching corner of the widget at the parent's corner plus the offset |
| `left`, `right`, `top`, `bottom` | The centre of the matching edge of the widget at the centre of the parent's edge plus the offset |
| `fill` | `w, h` are the parent's size less the margins, and `x, y` the left and bottom margins plus the offset. Use it for a backdrop. |
| `stretchTop`, `stretchBottom` | `w` is the parent's width less the left and right margins; the widget keeps its height and is held to the top or the bottom, the top or bottom margin away, plus the offset. A title bar, a status bar. |
| `stretchLeft`, `stretchRight` | `h` is the parent's height less the bottom and top margins; the widget keeps its width and is held to the left or the right, that margin away, plus the offset. A side bar. |

When anchors are applied:

- When the canvas metrics change (the aspect, through `Canvas::setScreen`, or `referenceHeight`) and once after the document is instantiated: every widget, the roots first and then each one's children (`Canvas::applyAnchors`).
- In `Canvas::update`, for the children of a widget whose size changed, and for a child whose anchor, offset, margin or size changed (`Canvas::refreshLayouts`). A root is not anchored again then, so a root the game moved stays where it was put.

A UI prefab that code puts under a widget (`Scene::instantiate(prefabId, parentWidget, position)`) has its anchored root held to that widget: its offsets are worked out against the parent from `position`, which is in the parent's space, so it starts there and follows the parent's size from then on.

Hit tests follow the resulting rectangle. A child's `x, y` stay local to its parent.

`Content/ui/pause.json` is an example: its backdrop uses `fill` and the menu's widgets use `center` with offsets.

## Layout

A widget with a `layout` arranges its children (`mh::ui::Layout`). Any widget can; a `group` is the one that draws nothing.

| Key | Default | Meaning |
|---|---|---|
| `layout` | `none` | `row`, `column` or `grid` |
| `layoutSpacing` | 0 | The gap between one child and the next |
| `layoutPadding` | `[0, 0, 0, 0]` | `[left, bottom, right, top]`: the room between the widget's edges and its children |
| `layoutAlign` | `start` | `start`, `center`, `end` or `stretch`. See below. |
| `layoutColumns` | 2 | `grid`: the cells in a row |
| `layoutFit` | `false` | The widget takes the size its children need, padding included |

A widget with no layout writes none of these keys.

| Layout | Children go | `layoutAlign` |
|---|---|---|
| `row` | One after another from the left | Across the row: `start` is the top, `end` the bottom, `stretch` gives each child the inside height |
| `column` | One under another from the top | Across the column: `start` is the left, `end` the right, `stretch` gives each child the inside width |
| `grid` | In rows of `layoutColumns` cells from the top left. Every cell is as large as the largest child. | Inside the cell: `start` is its top left, `end` its bottom right, `stretch` gives each child the cell's size |

- The children placed are those that are visible and have no anchor, in the order they are in the document. A hidden child takes no room. A child with an anchor is anchored to the widget instead: a background with `fill`, a badge on a corner.
- The layout sets the `x, y` of the children it places, and their size along a stretched side. What the document says for those is overwritten when it is instantiated.
- With `layoutFit`, the widget's size is worked out before its own anchor, so a fitted row anchored `bottom` stays centred whatever it holds.
- `Canvas::update` arranges a widget's children again when what the arrangement depends on changed: the widget's size or layout fields, a child added or taken away (`setParent`), shown or hidden (`visible`), or resized. A child's position is not part of it: a child a tween moves is not put back until one of those changes.
- Code that changes several of these in a frame needs no call: the next `Canvas::update` arranges once. `Widget::sizeToChildren` and `Widget::arrangeChildren` do it at once for one subtree.

```json
{"id": "menu", "type": "group", "anchor": "center", "w": 1, "h": 1,
 "layout": "column", "layoutSpacing": 12, "layoutAlign": "stretch", "layoutFit": true,
 "layoutPadding": [24, 24, 24, 24]},
{"id": "play", "type": "button", "parentId": "menu", "w": 260, "h": 56, "...": "..."},
{"id": "quit", "type": "button", "parentId": "menu", "w": 260, "h": 56, "...": "..."}
```

## Hierarchy

A widget may name a parent with `parentId`. An empty `parentId` makes it a root. In code: `Widget::parent`, `children` and `setParent`.

- **Position.** `x, y` are local to the parent's bottom-left corner when the widget has a parent, and canvas-absolute when it is a root. The draw transform, hit tests and clipping use the composed canvas position.
- **Alpha.** A widget's final alpha is its own alpha times the final alpha of its parent.
- **Depth.** `depth` stays absolute. It is not derived from the order of siblings.
- **Destroying.** Destroying a widget detaches its children. It does not destroy the subtree.
- **JSON.** `parentId` is omitted when empty. Validation rejects an unknown `parentId` and cycles.

The panel keeps a flat list of every widget for batching by depth, clipping and picking, whatever the hierarchy.

### Limits of the hierarchy

- A layout has one row or column: children do not wrap onto another line, and none takes a share of the room left over.
- There are no nested clipping panels.
- Widgets have no rotation.
- A child does not take its depth from its parent.

## Clipping

A panel can clip the drawing and the picking of its widgets to one rectangle in canvas space. The clip is a hard scissor rectangle: there is no soft edge, no clip material and no texture mask. A document has one clip rectangle.

| Key | Default | Meaning |
|---|---|---|
| `clipping` | `false` | Turns the clip on |
| `clipCenter`, `clipSize` | 0 | Centre and full width and height, in canvas units |
| `clipOffset` | `[0, 0]` | Added to the centre |
| `clipOcclude` | `false` | See below. Omitted from JSON when false. |

The rectangle is `center + offset ± size / 2` (`clipAabb()`). When `clipping` is on and `clipSize` is not positive on an axis, nothing is drawn and nothing can be clicked.

Saving omits `clipping`, `clipCenter`, `clipSize` and `clipOffset` when all four are at their defaults.

A scroll view does not scroll by sliding `clipOffset`. Leave the offset at 0 for a fixed clip window.

### Drawing

`Canvas::submit` converts the rectangle to framebuffer pixels, and the UI pass sets the scissor for each UI draw and restores the full extent afterwards. Widgets are culled against the rectangle by their scaled canvas AABB; a slider's AABB includes its knob.

### Picking

With clipping on, `Panel::pick` and `pickAll` reject a point outside the rectangle before any widget is tested, so the click falls through to what is behind the UI.

`clipOcclude` changes that. A widget whose scaled rectangle contains the point keeps the click, but the widget itself does not receive hover, press or click. Empty space outside the rectangle still falls through. `pointerOverWidget` is true while such a widget is under the cursor, so a game click stays on the UI.

In the editor's preview, selecting a widget ignores the clip, so widgets that hang outside the rectangle can still be selected.

## Color effects

A widget can stack up to three color-only effects with one shared tint:

`fade`, `hue`, `hit`, `negative`, `greyscale`, `posterize`, `flicker`, `contrast`, `alphaCutoff`, `alphaRound`, `changeColor`

- They run on the sampled texel, in screen color, before the widget tint.
- JSON uses `uiFx`, an array of entries with `name` and optional `amount` and `speed`, and `uiFxColor`. `uiFx` is omitted when no effect is live, and `uiFxColor` when the tint is white.
- Two widgets share a draw call only when their texture and their effect block match.
- The label keys `effect`, `effectColor` and `effectDistance` are a separate feature.

Outline, glow, blur and UV effects exist on world sprites only.

## Scroll view

A `ScrollView` is a widget that draws nothing and receives drags. A drag on it moves the widgets it lists, by setting their position to their base position plus the scroll offset. The clip rectangle of the panel stays fixed.

| Key | Default | Meaning |
|---|---|---|
| `movement` | `vertical` | `vertical`, `horizontal` or `both`. Omitted on save when vertical. |
| `content` | empty | Array of widget ids to move. Omitted when empty. |
| `restrictWithin` | `true` | Clamps the scroll. Omitted when true. |

### Content

Parent one content root under the scroll view and put everything else under that root. The whole subtree then follows the root.

- At run time the scroll view binds the ids in `content`, and moves only those widgets. Do not also list their descendants.
- The base positions are captured when the document is instantiated, after anchors are applied.
- A missing id is skipped and logged as an error. With empty content a drag does nothing.
- In the editor, `content` is filled automatically from the scroll view's direct children in the Hierarchy, in document order. A flat document that lists `content` and has no children keeps its list until children are parented.

### Clamping

With `restrictWithin`, the scroll is clamped so that the content stays within reach of the window:

- The content's extent is the union of the canvas AABBs of each bound widget's subtree, at scroll 0.
- The window is the panel's clip rectangle when clipping is on. Otherwise it is the scroll view's own rectangle, and a warning is logged once that clipping is recommended.
- When the content fits, the scroll stays at 0.
- Only the axes that `movement` allows are scrolled. The other axis stays at 0.

### Authoring tips

- Use anchor `none` on the content.
- Give the scroll view a lower depth than the interactive content, so buttons win the pick.
- A drag that starts on a button or a slider goes to that widget and does not scroll. A drag that starts on the backdrop or on the scroll view scrolls.

### Limits of the scroll view

There is no momentum, no spring back, no scrollbar and no mouse wheel scrolling.

## Tooltips

Each canvas owns one tooltip (`Canvas::tooltip()`): a label over an optional sprite background. It follows the pointer, is clamped to the screen, does not take the pointer, and has a high depth.

| Key | Where | Meaning |
|---|---|---|
| `tooltip` | widget | The text shown on hover. Empty or absent: no tooltip. |
| `tooltipKey` | widget | A localization key. The tip shows its text in the current language, and `tooltip` when no language has the key. |
| `tooltipDelay` | document root | Seconds of still hover before the tip shows. Default 0.5. `0` shows it on the same update. |
| `tooltipAtlas`, `tooltipSprite` | document root | The box behind the tip: a sprite of one of the document's atlases, drawn sliced (a rounded sprite keeps its corners) and tinted dark. |

Without `tooltipAtlas` and `tooltipSprite` the tip is text alone, which is hard to read on a light scene.

Behaviour:

- The tip shows after the pointer rests on the widget for the delay. Pointer motion while waiting restarts the delay. A press, or leaving the widget, hides it.
- It appears with an alpha tween, and optionally a scale tween.
- In code, `show(text)` and `hide()` drive it directly.

Font: the tip prefers a FreeType face among the fonts the document loaded, because it has the accents a translated tip needs. Otherwise it takes any loaded font. A prefab appended later that brings the first FreeType face gives it to the tip. A document with no label and no input loads `ui/fonts/default` for the tip.

The tip lives on the same panel as the widgets, so an active clip rectangle clips it too. Use a canvas without clipping for HUD tips.

## Tweens

`mh::ui::Tween` animates a widget's alpha, scale or position, or a float through a binder.

| Member | Values |
|---|---|
| `duration` | Seconds |
| `ease` | `Linear`, `EaseIn`, `EaseOut`, `EaseInOut`, `BounceIn`, `BounceOut`, `BounceInOut` |
| `style` | `Once`, `Loop`, `PingPong` |
| `onFinished` | Called when a `Once` tween ends. `Loop` and `PingPong` do not finish. |

The bounce curves stay within 0..1 and pull back three times. `BounceOut` settles onto the end and `BounceIn` reverses that.

Bind a tween with `bindAlpha`, `bindScale`, `bindPosition` or `bindFloat`, then call `play()`. The canvas updates the tweens that widgets own.

A position tween on an anchored widget keeps the widget where the tween puts it: each step works the anchor offsets out again, against the parent for a child and against the canvas for a root, so the next pass over the anchors does not move it.

### Tweens in the document

A widget can save tweens in its `tweens` array:

| Key | Default | Meaning |
|---|---|---|
| `property` | `position` | `position`, `alpha` or `scale` |
| `style` | `once` | `once`, `loop` or `pingpong` |
| `ease` | `linear` | `linear`, `easeIn`, `easeOut`, `easeInOut`, `bounceIn`, `bounceOut`, `bounceInOut`. `bounce` is read as `bounceOut`. |
| `duration` | 1 | Seconds |
| `from`, `to` | 0, 1 | For `alpha` and `scale` |
| `fromX`, `fromY`, `toX`, `toY` | 0 | For `position` |
| `playOnStart` | `true` | |

A tween of style `once` publishes `finished` on the widget's mailbox when it ends. See `docs/messaging.md`.

### Widget scale

`Widget::scale` (default 1) scales the drawing, the clip culling and the hit tests about the widget's centre. `setScale` keeps the factor at or above 0.01. A widget with a factor near 0 does not receive a click.

### Limits of tweens

There is no curve editor.

## The editor

### Creating widgets

Create → UI has an entry for each widget type. The Inspector edits the keys described above:

- **Every widget:** Enabled, Anchor and Anchor offset.
- **Widgets with a sprite:** the atlas and the sprite, as combos filled from the open document (not free text).
- **Label:** text, font, size, align, effect, max width.
- **Input:** text, placeholder, font, size, align, character limit, `onSubmit`.
- **Button:** state sprite combos and the disabled color.
- **Toggle:** on and off sprite combos.
- **ScrollView:** Movement and Restrict within. A new one is 400 × 300, depth 0, vertical, restricted, with empty content. Its content comes from its Hierarchy children; there is no field to type ids.

With no widget selected, the Inspector shows the document: name, reference height, modal, the clipping toggle with its centre, size and offset, and the path.

The Hierarchy has a Parent combo and an indented list for `parentId`. Reparenting, creating and deleting keep a scroll view's `content` in step.

A click on a widget in the preview selects it and shows it in the Hierarchy: the widgets that hold it are opened and the list scrolls to it.

The preview does not run actions: a button's `onClick` and an input's `onSubmit` are stubs there. The preview draws with the clip applied and refreshes when an anchor or the reference height changes.

### The atlas maker

With a UI document open:

1. **Add an atlas.** Use Add atlas in the UI Atlas dock, or Create → UI → Atlas. A dialog asks for the width and height (default 2048 × 2048, clamped to 64..4096). The editor writes a blank RGBA PNG named `{id}.png` beside the UI document, or under `Content/ui/` if the document is not saved yet. It sets the atlas `image` to that relative path, with no sprites. The dialog stays open if the PNG cannot be written.
2. **Add a sprite.** With an atlas selected, Add sprite opens an image file dialog. The editor loads the image, places it in the sheet with a shelf packer and 1 px of padding, saves the PNG, and appends a sprite with the rectangle it chose. The sprite's name is the file's stem, made unique.
3. **Edit a sprite.** The UI Atlas dock lists the atlases, the id, the sheet's path and size (read only), and the sprites. A selected sprite shows its Rect (four integers, an override for advanced use), its borders, and its derived UV when the sheet's size is known.
4. **Rename.** Renaming an atlas id or a sprite name updates the widgets that referenced the old value.

Details:

- The sheet's path is read only in the dock. There is no Browse button and no way to pick another texture there.
- An atlas with an empty `image` shows Create blank sheet…, which opens the same dialog and attaches a sheet without adding a second atlas.
- The document's rectangles change only after the PNG is saved. Cancelling the dialog, or a failed save, leaves the atlas unchanged.
- When a sprite does not fit, the editor first repacks every sprite at the current size. If that fails it grows the sheet, up to 4096, and repacks all: a sheet that is not square first becomes square at `max(w, h)`, and then doubles.
- After a grow or a repack the editor saves the UI document automatically when it has a path. Otherwise the status line reminds you to save.
- A new UI document starts with no atlas. A document that already embeds atlases loads unchanged.

The packing helpers are part of the editor only. The game reads the document as saved, with `loadDocument`, and looks sprites up with `Atlas::get(name)`.

Through MCP the same work is done with `ui_create_atlas`, `ui_atlas_set`, `ui_atlas_set_sprite`, `ui_atlas_delete_sprite` and `ui_list_atlases`. See `docs/editor-mcp.md`.
