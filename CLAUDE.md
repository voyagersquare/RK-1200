# RK-1200: notes for Claude

- The user writes in Croatian; answer in Croatian.
- **Always deliver a Windows installer**, also for test builds: CI (`.github/workflows/build.yml`)
  builds `RK-1200-Setup-x.y.z.exe` with Inno Setup (`packaging/windows/RK-1200.iss`) on every
  push. Give the user the link to the `RK-1200-Setup` artifact. Bump `project(RK1200 VERSION …)`
  in `CMakeLists.txt` for each delivered round of changes.
- User files live in `Documents/RK-1200/` (Projects, Sounds, Sequences, Exports, Samples), see
  `src/app/AppFolders.h`.
- Core logic (`src/core`) is plain C++ and unit-tested: `tests/CoreTests.cpp` (engine) and
  `tests/FirmwareTests.cpp` (front panel: press buttons, read the LCD). Run `ctest` before pushing.
- The panel is rendered in Blender from `assets/panel/layout.json`
  (`assets/blender/build_panel.py`); re-render after layout or material changes.
- Croatian user guide: `docs/UPUTE.md`; keep it in step with features.
