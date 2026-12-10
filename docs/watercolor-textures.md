# Textures for the Watercolor comic style

This file says how to prepare textures for the Watercolor comic visual style (`watercolor_comic`), so that the picture reads as painted by hand.

The style paints the light, the shade, the lines and the paper. It cannot invent the colour of a surface: that comes from your textures.

## The two kinds of texture

**Textures with detail**: rock, wood, cloth, a painted character. Set `surface` to `watercolor` in Scene Settings > Watercolor comic > Surface, or in the `watercolor` object of the MCP tool `set_scene_settings`. The default is `none`, which leaves the textures as painted. The `watercolor` filter turns the fine noise of a texture into flat patches with a brushed border and keeps the borders between colours sharp. You do not need to paint anything.

**Textures of flat colours**: a palette, where every face of a model reads one point of one colour cell. The filter has nothing to work on and changes nothing. These textures are painted by hand. The rest of this file is about them.

## What a palette texture can and cannot do

Every face reads a single point of the texture. Whatever you draw inside a cell (strokes, grain, stains) never shows on the model: the face takes one colour from the cell and stays flat. Only the colour of each cell reaches the screen.

So with a palette, the work is on colour:

- **Keep the layout.** Do not move, resize or reorder the cells: the models point at them. Save your version next to the original and assign it to the material, so the original stays untouched.
- **Lift the colours toward the paper.** Watercolour is pigment over a light sheet, so its colours are lighter and softer than a game palette. Lower the saturation a little and raise the lightness of the mid and dark cells.
- **Take out the very dark cells.** The style already darkens what is out of the light with its own cool shade and draws the dark with ink. A near-black cell under that shade turns into a hole in the picture. Bring the darkest cells up to a mid tone.
- **Warm lights, cool darks.** Shift the light cells slightly toward yellow and the dark ones toward blue or violet. The shade colour of the scene does the same, and the two agree.
- **Few hues.** A painter works with a handful of pigments. Pull neighbouring hues together (all the greens toward one green, all the browns toward one brown) so the scene looks mixed from the same box.
- **No pure white, no pure grey.** White is the bare paper: keep it for what must shine. Tint the greys warm or cool.

## Get strokes and stains on a surface

For brushwork to show on a model, its faces must cover an area of a texture and not a point. That means leaving the palette for the pieces that matter most.

- **Give the large pieces their own texture.** Walls, roofs, the ground and the main characters fill the screen. Unwrap them again in your modelling tool so that each face covers a piece of the texture, and paint that texture.
- **Paint uneven washes.** Let the colour be lighter in the middle of a shape and deeper toward its edge, where the pigment gathers as it dries. Leave small patches of bare paper. Let the strokes of the brush show, long and all in two or three directions.
- **No photographic detail and no fine noise.** If the source has it, the `watercolor` surface filter flattens it for you.
- **No painted light.** Do not paint shadows, ambient occlusion or highlights into the texture. The style draws those, and painted ones stay still while the light moves.
- **Small props can stay on the palette.** Flat colour on a small object reads as a single touch of the brush, which is what a painter would do.

## Terrain

The terrain blends its four layers before the style sees them, so the `watercolor` filter does not apply to it. Paint the four layer textures as washes, with the same rules as above.

## What the style gives you without painting

Before you touch a texture, try the settings of the scene. They give a hand-made look to flat colour on their own. Each one is a field in Scene Settings > Watercolor comic and a key of the `watercolor` object of `set_scene_settings`.

| Setting | Key | What it changes |
| --- | --- | --- |
| Hatch | `hatch` | The weight of the pencil strokes in the shade. |
| Shade | `shade` | The colour of what is out of the light. |
| Line | `line` | The width of the outlines. |
| Ink | `ink` | The colour of the outlines. |
| Boil | `boil` | How far each new drawing lands from the last one, as if redrawn by hand. |
| Hatch interval | `hatchInterval` | The seconds between two drawings of the pencil strokes. |
| Vignette | `vignette` | How much of the sheet is left unpainted around the picture. |
| Paper interval | `paperInterval` | The seconds the picture stays on one sheet of paper before it changes. |

For the ranges and defaults of these keys, see `guide(topic="visual-style")`.
