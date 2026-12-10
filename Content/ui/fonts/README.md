# UI fonts

## BMFont (fallback)

`default.fnt` + `default.png` — original 5x7 ASCII pixel font (AngelCode text BMFont, single page, unpacked). Generated for Mostly Harmless Engine UI labels; no third-party font binary.

Replace with BMFont tool exports: text `.fnt`, one page, `packed=0`. Reference from labels as `ui/fonts/<name>` (`.fnt` optional).

## FreeType (TTF/OTF)

`DejaVuSans.ttf` — DejaVu Sans 2.37 (Bitstream Vera / Arev derivative). See `DejaVuSans.LICENSE.txt`.

Reference from labels/inputs as `ui/fonts/DejaVuSans.ttf` (or `ui/fonts/DejaVuSans`). Glyphs rasterize on demand into a dynamic atlas. `fontSize` sets both Label scale and the FreeType pixel size used when the face is first loaded for that document font key.

FreeType faces are shaped with HarfBuzz (kerning, ligatures, mark offsets). BMFont stays one glyph per codepoint. Caret movement assumes left-to-right clusters.
