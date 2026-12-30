# CLAUDE.md

Cheese Mapper: desktop/Android app for drawing orienteering maps, a renamed copy of OpenOrienteering Mapper. C++14, Qt 5 Widgets, CMake.
This repo (`thomascuriger/cheese-mapper`) is a copy of the upstream `OpenOrienteering/mapper`. GPLv3.

## Build, run, test (Windows)

The toolchain is MSYS2 **UCRT64** in `C:\msys64\ucrt64`; it is not on the global PATH. Use the helper:

```powershell
.\dev.ps1 build | run | test | ide | configure
```

It sets PATH, `GDAL_DATA` and `PROJ_LIB`, and builds Debug with Ninja into `build-debug/` (git-ignored).

Single test (much faster than the full suite):

```powershell
$env:Path = "C:\msys64\ucrt64\bin;$env:Path"; $env:GDAL_DATA = "C:\msys64\ucrt64\share\gdal"
cmake --build build-debug --target grid_t
ctest --test-dir build-debug -R '^grid_t$' --output-on-failure
```

- LAZ point clouds need the optional package `mingw-w64-ucrt-x86_64-laszip`. Reconfigure after installing it.
- `INSTALL.md` says `mingw64`; that is outdated, MSYS2 no longer ships GDAL, PROJ and Qt5-base there. Use `ucrt64`.
- Without `GDAL_DATA`, `template_t` and `file_format_t` fail. That is the environment, not a code bug.
- CI (`.github/workflows/ci.yml`) builds Windows with **MSVC** + vcpkg, plus macOS, Linux and Android. Avoid GCC-only code; a green local build does not prove MSVC compiles.

## Tests write into the source tree

`symbol_set_t` regenerates `symbol sets/`, `examples/`, `test/data/templates/world-file.xmap` and
`translations/map_symbols_*.ts`. A run also leaves `test/data/export/issue-1024-clipping.tmp.png`.

- Check `git status` **before** and after running the full suite.
- Clean up only what the test run changed. If any of those files were already modified before, they are the user's work: do not `git restore` them.
- With `core.autocrlf=true`, many of these files show as modified through line endings only. `git diff --stat` shows the real changes.
- `symbol_set_t` rewrites `world-file.xmap` while `template_t` may be reading it, so `template_t` can fail in a parallel run after a fresh checkout. Rerun it before looking for a bug.
- Never include these files in a commit unless symbol sets are what the task is about. In that case edit `symbol sets/src/*.xmap` and let the test generate the `.omap` files.

## Layout

- `src/core`: map model, georeferencing, `objects/`, `symbols/`, `renderables/`
- `src/core/courses`: controls, courses and their display; not part of the map objects
- `src/fileformats`: native XML (`.omap`/`.xmap`), OCD import/export, course exports
- `src/gdal`: GDAL/OGR import, export and templates
- `src/gui`: windows, dialogs, `map/` (map editor), `symbols/`, `widgets/`
- `src/tools`: drawing and editing tools. `src/templates`: background images, tracks and maps
- `src/undo`, `src/sensors` (GPS, compass), `src/util`, `src/android`
- `test/`: one Qt Test executable per `*_t.cpp`, registered in `test/CMakeLists.txt`
- `3rd-party/`: vendored code, leave alone
- `doc/feature-inventory.md`: existing features with their code location, and missing features compared with OCAD.
  Read it before planning a feature; update it when a feature is added or removed.
- `TODO.md`: planned features in suggested order. Tick items there when they are done.
- `CHANGELOG.md`: changes compared with upstream. Add each finished feature, from the user's point of view.

## Conventions

- Tabs for indentation; opening brace of functions and blocks on its own line. Match the surrounding file.
- The visible name is "Cheese Mapper". Keep "OpenOrienteering" in the namespace, copyright notices, settings path, file format and package identifiers.
- Code lives in `namespace OpenOrienteering`. New files get the GPL header.
- Includes: own header first, then std/Qt, then project headers as `"core/map.h"` (relative to `src/`).
- Use `QLatin1String`/`QStringLiteral`; user-visible text goes through `tr()`.
- New source files must be added to the matching `CMakeLists.txt`.
- `add_unit_test()` in Debug builds links only the sources listed for that test. If a class gains a dependency, extend the list in `test/CMakeLists.txt`.
- Do not hand-edit translations in `translations/*.ts`; they come from Weblate.
- Changes to the native file format must keep old maps loadable; cover them in `file_format_t`.
- Commit messages: `Area: Short imperative summary`, e.g. `OgrFileExport: Use UTF-8 when exporting vectordata`.
