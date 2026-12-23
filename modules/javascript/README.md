# JavaScript and TypeScript Module (QuickJS-ng) for Godot 3.x

This module integrates [quickjs-ng](https://github.com/quickjs-ng/quickjs) (v0.18.0) into Godot 3.x (`3.7.dev`), enabling native **JavaScript** (`.js`, `.mjs`, `.jsc`) and **TypeScript** (`.ts`, `.mts`) scripting in both the **Godot Editor** and **exported games** with **zero npm dependencies**.

## Features

- Full dynamic bindings for `ClassDB`, all 27 `Variant` types, all Engine singletons, `GlobalConstants`, and ~88 GDScript built-in global functions.
- Built-in C++ TypeScript-to-JavaScript transpiler (`TSTranspiler`) with 1:1 line preservation and Godot decorators (`@tool`, `@class_name`, `@icon`, `@export`, `@onready`, `@signal`, `@rpc`, `@rset`).
- Native ES Module loader (`"godot"`, `res://`, and relative imports).
- Async/await signal helpers (`to_signal()`, `obj.once()`), `console.*`, `setTimeout`, `setInterval`, and `queueMicrotask`.
- Editor integration: `JSScript`/`TSScript` icons, JS/TS syntax highlighter, context-aware autocomplete, live call hints, Ctrl+Click lookup, and `godot.d.ts` / `tsconfig.json` / `jsconfig.json` generators under **Project → Tools**.
- Export plugin (`EditorExportJS`) that excludes `*.d.ts` and pre-transpiles `.ts`/`.mts` into compiled JS.

When used inside the **GodotJS** superproject, complete documentation and the playable demo live at the parent repository root (`../docs/` and `../basic-demo/`).

## Building (Linux x86_64)

```bash
# Editor
scons platform=x11 target=release_debug tools=yes debug_symbols=no linker=gold -j4

# Debug export template
scons platform=x11 target=release_debug tools=no debug_symbols=no linker=gold -j4

# Release export template
scons platform=x11 target=release tools=no debug_symbols=no linker=gold -j4
```

## Running the Automated Tests

```bash
./bin/godot.x11.opt.tools.64 --no-window --audio-driver Dummy --path modules/javascript/tests
```
