# Characters: facial expressions and puppets

This topic covers the expression rig, which moves a character's face through parameters (blend shapes, expressions, blinking, gaze, lip sync), and puppets, which are 2D characters cut into pieces that the same parameters deform.

## Expression rigs (faces)

Create a rig with `create_node(kind="expressionRig", parent=<character root>)` and configure it with `set_expression_rig`.

The rig does not create a node. It is placed on the node you pass as `parent`, which must be the root of the character (the node that has its meshes below it).

The rig also works in the editor, so a face can be set and looked at without Play.

### Parameters

A character moves through parameters: a name and a value between two ends.

Each mesh on that node or below it that has blend shapes follows the parameter that has the same name as each shape. If the parameter does not exist it is created automatically, from 0 to 1.

An imported model with blend shapes works without any configuration. Call `set_expression_rig(name)` with only the name to see which parameters it found.

### Set values

`values={"MTH_A": 1, "EYE_DEF_C": 0.5}` sets parameters. `reset=true` returns them to their rest value first.

### Expressions

`expressions=[{"name": "alegre", "entries": [{"parameter": "MTH_SMILE1", "value": 1, "mode": "set"}]}]` defines the faces. It replaces the list. `mode` is `set`, `add` or `multiply`.

`expression="alegre"` puts on a single expression. It fades in over `fade` seconds while the others fade out. `expression=""` removes them.

### Where blend shapes come from

Blend shapes come from the model file. The importer reads them only on characters with a skeleton.

If the meshes of an already imported model have no blend shapes, reimport it (`reimport_asset`) so that they get them.

### Life: what the character does by itself

`life` in `set_expression_rig` describes what the character does by itself. It is given all at once: whatever is not included stays off, and `life={}` turns everything off.

A puppet file can carry its own `life`. The rig takes it unless the scene has another one.

| Key | What it does |
| --- | --- |
| `blink` | Closes each target towards its `closed` value every `interval` seconds, more or less, never at a fixed rhythm. |
| `breath` | Adds a slow wave from 0 to `amount` to a parameter, with a period of `period` seconds. |
| `gaze` | What the gaze moves. |
| `springs` | What hangs and swings (hair, ribbons). |
| `lipSync` | The mouth opens with the voice. |

**`blink`.** A blend shape that closes the eye at 1 takes `closed: 1`. A parameter where 1 is open takes `closed: 0`.

Example: `life={"blink": {"targets": [{"parameter": "EYE_DEF_C", "closed": 1}], "interval": 3.5}}`.

**`gaze`.** Each target receives `amount` when the gaze is fully towards its axis (`x` to the character's right, `y` up). The gaze is given with `look=[x, y]` (from -1 to 1) or with `lookAt=[x, y, z]`, a point of the world that the character keeps looking at.

**`springs`.** Each spring follows the sum of its `inputs` with a delay and an overshoot, at `frequency` swings per second. How far behind it is, times `scale`, is added to `output`. `move` adds the sideways movement of the node itself.

**`lipSync`.** The mouth follows how loud the `Sound` on the rig's node or below it is, or the one on the node named in `sound`, a path from the rig's node.

- Below `floor` the mouth stays closed.
- `gain` is how much it opens with the volume.
- Fully open, it adds `amount` to the parameter.
- It works by volume, not by vowels, and it does not depend on the volume at which the sound is heard.
- Sounds do not play in the editor. To test the mouth, `voice=0.2` fixes the level and `clearVoice=true` returns it to the sound.

Example: `life={"lipSync": {"parameter": "mouth_opened", "gain": 4}}`.

### The face in a clip

A `.mhclip` can carry `"parameters": [{"name": "mouth_opened", "keys": [{"t": 0, "v": 0}, {"t": 0.25, "v": 1}]}]` next to the bone tracks.

The character's `Animator` passes them to the rig on its own node, on a node above it, or on a node directly below it. They sit between the base value and the expressions.

When you import a model whose animation moves blend shapes (shape keys with keyframes in Blender, exported to glTF with animation), those tracks are created automatically with the name of each shape.

### A sprite face on a 3D character

The puppet is created under the head bone (`create_node kind=puppet` with that bone as parent), so it goes with the head in any animation.

1. Place its node on the front of the face, with +Z coming out of the face and +Y towards the top of the head (`set_transform`). Bones usually have rotated axes, so the local rotation is not 0. If the skeleton has a scale, for example 0.01, the node needs the inverse.
2. Call `set_puppet` with `lit=true` and `wrap=[x, y, z]`: half the width, half the height and half the depth of the head, in metres. The drawing is wrapped over that ellipsoid and takes its light. Without `wrap` it is a flat sticker.
3. The origin of the puppet file must be the centre of the face. `pixelsPerUnit` adjusts its size.

If the character already has an expression rig, the puppet does not get its own and follows that one. The same rig moves the blend shapes and the drawn face, with its expressions, its blinking and its mouth.

The wrap is an ellipsoid: it does not follow the nose or the chin. What is drawn very low or very far to the side sinks behind them if the radii are tight.

### Expression rigs from a behaviour

With `ExpressionRig.h`:

- `setParameter`, `parameter`.
- `value`: the value that is drawn, with the expressions on top.
- `setExpression(name, fade)`.
- `addExpression(name, weight, fade)`, to add one on top of those already on.
- `clearExpressions`.
- For the gaze: `setLook(x, y)`, `lookAt(point)` and `clearLook()`.

### Turn a node on or off

`set_active(name, active)` turns a node on or off. A node that is off is not drawn and not updated, and the scene keeps it.

## Puppets (2D characters)

A 2D character is a drawing cut into pieces that the parameters deform.

- `create_node(kind="puppet")` creates the node with the puppet and the expression rig that moves it.
- `set_puppet(name, file="Content/Heroe.mhpuppet")` gives it its file.
- `set_expression_rig` on that same node moves its parameters and sets its expressions.

### Import a drawing

`import_puppet(path="C:/.../dibujo.psd", name="Heroe")` converts a source into `Content/Heroe.mhpuppet` and `Content/Heroe_atlas.png`. The source is one of:

- A layered PSD (8 bits, RGB). Each visible layer is a piece, in the order of the file.
- A folder with one image per part. The parts are taken by file name, the first one at the back. If all the images have the same size, each part stays in its place.

The result is the cut drawing, still without parameters: it looks the same as the drawing.

### Import an Inochi2D model

An Inochi2D model (`.inp` or `.inx`, with PNG or TGA textures) comes in with the same call, `import_puppet(path="Source/Aka.inx", name="Aka")`, and arrives already rigged.

- Each part is a piece, in the order the model draws them.
- The textures go to an atlas of 4096 (smaller if they do not fit).
- Each parameter of the model is a parameter of the puppet. A two-axis parameter becomes two (`<name> X` and `<name> Y`, with `::` replaced by a space).
- What each parameter does to a part (its deformations and transforms, and those of the nodes above it) is measured at each key and stored as a layer (`layers`) of that piece.
- Masks clip to the outline of what the texture of their source shows: a piece `<source> Mask` that is not drawn and moves with the source.
- Multiply parts and composites multiply (`blend`).
- The physics of the model becomes `springs` of its `life`, together with blinking, breathing and gaze.

Limits:

- BC7 textures and Dodge masks are not read.
- The rotation of a node in X and Y (a turn in depth) is ignored.
- `keepRig` does not apply: the rig comes from the model.

### Edit parameters, meshes and forms with `puppet_edit`

`puppet_edit` takes `file="Content/Heroe.mhpuppet"`.

- Without `ops` it returns what the puppet has.
- With `piece="boca"` it returns that whole piece.
- The `ops` are applied all or none.

To make a mouth open:

1. `{"op": "setParameter", "name": "mouthOpen"}`.
2. `{"op": "setKeys", "piece": "boca", "parameters": ["mouthOpen"], "points": [[0, 1]]}`. The piece now has two forms, 0 (closed) and 1.
3. Read the piece, move its vertices (pixels of the canvas, x to the right, y down) and send `{"op": "setForm", "piece": "boca", "form": 1, "vertices": [...]}`.

**Meshes.** `remesh` (with `cell` in pixels) rebuilds the mesh of a piece from its image. `setVertices` gives it the vertices by hand and computes the triangles. `setForm` also changes `opacity` and `order` of a form.

**Deformers.** `addDeformer` creates one of two types:

- Rotation (`"type": "rotation"`, with `pivot`): what hangs from it rotates and scales around that point.
- Warp grid (`"type": "warp"`, with `bounds` and `columns`/`rows`): bends what is inside.

`setParent` hangs a piece or a deformer from another deformer. At rest deformers change nothing, so hanging a piece does not move it.

Deformers get keys with `setDeformerKeys` and a form at each key with `setDeformerForm`: `angle`, `scale` and `pivot` for a rotation deformer, `points` for a grid.

A head turn is a grid around the face with the central column of points shifted in the keys at the two ends.

**Clipping.** `{"op": "setClip", "piece": "pupila", "clip": ["blanco del ojo"]}` draws the pupil only inside the white of the eye.

**Expressions and life in the file.** `setExpressions` and `setLife` (the same format as `life` in `set_expression_rig`). The rig of any node that uses the puppet takes them from the file.

**Renaming and removing.** `renamePiece`, `renameDeformer` and `renameParameter` (with `to`) change the name everywhere it is used. `removePiece` removes a piece.

**The puppet editor.** `open=true` opens the file in the puppet editor, where the same things are done by hand: drag vertices at the key the parameters are at, add and remove vertices, create keys. In that window, **Play** shows the puppet as in the game: it blinks, breathes, looks at the pointer, and the mouth follows a voice slider.

### Change the drawing without losing the rig

Call `import_puppet` again with the same `name`. The parameters, deformers, expressions and life are kept, and each piece with the same name keeps its keys and forms.

The response says which pieces:

- stayed the same (`kept`),
- were rebuilt because their layer moved (`remeshed`),
- are new (`added`),
- disappeared (`dropped`).

With `keepRig=false` the puppet starts without a rig.

### Write the `.mhpuppet` by hand

The `.mhpuppet` file is JSON and can be written by hand. The format is in `Engine/include/MostlyHarmless/PuppetAsset.h`.

- `parameters`.
- `deformers`: rotation, with a pivot, or grid, which bends a rectangle.
- On each piece or deformer, its `keys` (one or two parameters and the values where there is a form) and its `forms` (what it looks like at each key: vertices, opacity, order; pivot, angle and scale; or the points of the grid).
- `clip` clips a piece to the mesh of other pieces (the pupil inside the white of the eye).
- `layers` adds to the form of a piece what other parameters move. Each layer has its `keys` (one or two parameters) and its `forms` with `offsets` (dx, dy of each vertex) and `order` (how much the order changes). Layers add up, so a piece can follow many parameters.
- `blend: "multiply"` makes the piece multiply what is behind it (shadows). In the UI and in the puppet editor those pieces are not drawn.

Everything is in pixels of the drawing's canvas, with y down.

After changing the file, call `set_puppet(name, reload=true)`.

### Where a puppet is seen

In the world a puppet is a flat sheet in the XY plane of the node, facing +Z, with its feet at the node. It works in 3D and 2D scenes.

By default it is drawn unlit, like a sprite.

With `set_puppet(name, lit=true)` it receives the light, the visual style, the fog and the shadows of the scene and casts its own shadow. This is what you want for a character standing in a 3D set. With light, soft edges become hard.

### A colour for one piece

From a behaviour, `Puppet::setPieceColor("iris", {0.2f, 0.5f, 0.9f})` multiplies the picture of the piece of that name by a colour. The other pieces stay as they are, and the piece is still cut to the pieces it names in `clip`. This is how one drawing serves any eye, hair or skin colour: draw the piece in white or grey and give it its colour in the game.

- `Puppet::setColor` still multiplies the whole puppet, on top of the pieces' colours.
- White takes a piece's colour away. `clearPieceColors()` takes all of them away.
- A name that no piece has does nothing.
- The colours are not saved with the scene: the behaviour sets them when the scene starts.

### Size

`pixelsPerUnit` is the number of pixels of the drawing that make one metre (1000 by default on import).

### Puppets in the UI

A widget of type `puppet` shows a puppet in the UI: `ui_create` with `kind="puppet"`, then `ui_set` with `puppet="Content/Heroe.mhpuppet"` and, optionally, `expression="alegre"`.

The drawing is fitted whole into the rectangle of the widget.

From a behaviour, `PuppetWidget::rig()` gives its rig, to change parameters and expressions, and `PuppetWidget::setPieceColor` gives one piece a colour, as `Puppet::setPieceColor` does.

### A UI file of its own for the scene

A new scene uses `ui/scene_hud.json`, which other scenes share. `set_scene_settings(uiFile="ui/mi_escena_hud.json")` gives the scene its own file. If the file does not exist it starts empty and is written on save.

In the UI, `y` counts from the bottom.

When you create widgets with `ui_create` without `parentId`, they hang from the selected widget: call `ui_select()` without an id first. The same happens with `create_node` without `parent`.

See `guide(topic="ui")` for the rest of the UI.
