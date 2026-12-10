# Localization

This file covers the project's languages: the `locale/<code>.json` files, the MCP tools that edit them, text keys on UI widgets, and how a behaviour and the running game pick and change the language.

## Language files

Each language of the project is one file, `locale/<code>.json`:

```json
{"name": "Español", "strings": {"pause.title": "Juego en pausa", "hud.score": "Puntos: {n}"}}
```

- The code is in the file name: two or three lowercase letters, and optional parts after a hyphen (`es`, `en`, `pt-BR`). `ES` is not valid.
- A key has 1 to 128 characters: letters, digits, `.`, `_` or `-`.
- `project.json` stores the default language in `localization.defaultLanguage`.

## Tools

### `get_localization`

`get_localization` lists the languages (`code`, `name`, `strings`, `missing`), every key, the default language and the preview language.

- With `language`, it adds that language's texts and the keys it lacks.
- With `key`, it returns the text of that key in each language (`null` where it is missing).

### `set_localization`

`set_localization(language, strings?, name?, remove?, defaultLanguage?, previewLanguage?)` creates the language if it does not exist and merges `strings` into it. The first language created becomes the default.

- A text of `""` or `null` removes the key from that language.
- `remove` without `language` removes the keys from every language.
- Everything is checked before anything changes.
- The result is saved at once, like the Save button of the tab.

Errors: `language_required`, `bad_language_code`, `unknown_language`, `bad_key`, `bad_text`, `locale_file_unreadable` (the file exists and cannot be read: fix it by hand).

### `remove_language`

`remove_language(language)` deletes the file. If it was the default language, the first one that remains becomes the default.

## Text keys in the UI

- `ui_set` accepts `textKey` (label), `placeholderKey` (input) and `tooltipKey` (any widget).
- `ui_create` accepts `textKey`.

The widget shows the text of that key in the current language and changes by itself when the language changes.

`text`, `placeholder` and `tooltip` are shown when no language has the key. Write them in the default language.

`""` removes the key from the widget. A malformed key answers `bad_locale_key`. `textKey` on a widget that is not a label answers `text_key_label_only`.

## Missing keys

A key that is missing in the current language is shown in the default language. The game log reports it once per key.

## From a behaviour

```cpp
#include "MostlyHarmless/Localization.h"

mh::tr("pause.title");
mh::tr("hud.score", {{"n", std::to_string(score)}});   // fills {n}
mh::localization().setLanguage("en");
```

- `mh::tr(key)` returns the text of a key. The second argument fills placeholders such as `{n}`.
- `mh::localization().setLanguage("en")` changes the language of the whole game.
- `languages()` gives the codes and names, for a language menu.
- A text set with `setText` does not follow the language. Use `label->setTextKey("key")`, or set the text again when `mh::localization().serial()` changes.
- The game does not save the chosen language. If the game needs that, save it and call `setLanguage` at start.

## Fonts

The bitmap font `ui/fonts/default` only has ASCII. An accented letter or an ñ comes out as a gap, and the log reports it. For translated texts use `ui/fonts/DejaVuSans.ttf`.

## Which language the game starts in

The game starts in the language of the system (or of the browser) if there is a file for it. `es-AR` finds `es`. Otherwise it starts in the default language.

- `Game.exe --language es` chooses one.
- `?lang=es` in the address of the web version chooses one.

## Debug server

On the game's debug port, `{"type":"language"}` answers the current language, the default one and the list. With `"code":"en"` it changes the language of the running game. It answers `unknown_language` if there is no file for that code. See `guide(topic="debugging")`.

## Preview language in the editor

The editor shows the UI view in the default language. `set_localization(previewLanguage="es")` or the Preview language combo of the tab changes it. The game is not affected.
