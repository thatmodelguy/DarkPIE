# DarkPIE

A dark-themed [GlovePIE](https://glovepie.org/) compatible script host for Windows. Load original `.pie` scripts and map speech, keyboard, mouse, controllers, MIDI, and OSC.

## Standalone build

A portable Windows build is `DarkPIE.exe` plus the Qt files next to it. Run **as administrator** so games can see injected keys (same as GlovePIE).

## Build from source

Qt 6.8 (MSVC 2022, 64-bit) and CMake 3.21+ are required. Qt is in `qt/6.8.3/msvc2022_64`, and CMake picks it up from there.

Visual Studio brings its own CMake; this is the one the existing `build` folder was generated with (adjust the edition if yours differs):

```
C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe
```

Add that folder to `PATH`, or call `cmake.exe` by its full path. From PowerShell:

```powershell
$cmake = "C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
& $cmake -S . -B build
& $cmake --build build --config Release --target DarkPIE
```

The executable is `build\Release\DarkPIE.exe`.

## Tests

`darkpie_tests` is a console program covering the lexer, parser, script checker and VM. It prints `all tests passed` on success.

```powershell
& $cmake --build build --config Release --target darkpie_tests
& "C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\ctest.exe" --test-dir build -C Release --output-on-failure
```

Running `build\Release\darkpie_tests.exe` directly gives the same result with one line per check.

For physical-controller checks, use the [controller hardware checklist](docs/controller-hardware-checklist.md).

## Release

`scripts\release.ps1` bumps the patch version in `CMakeLists.txt`, builds and tests, creates `dist\DarkPIE-<version>-windows.zip`, commits the bump, and publishes the annotated GitHub tag and release. The working tree must be clean on `main`, and `gh` must be authenticated.

```powershell
.\scripts\release.ps1
```

Pass an explicit version or release notes when needed, or use `-DryRun` to build, test, package, and validate without publishing:

```powershell
.\scripts\release.ps1 -Version 0.2.0 -ReleaseNotesFile .\release-notes.md
.\scripts\release.ps1 -DryRun
```

## Example scripts

`scripts\examples` holds two GlovePIE scripts; open them with File > Open or paste them into a tab:

- `voice_keys.pie` — phrases to keys, a modifier chord, an `if` block that types into Notepad, and `debug = Microphone.CompletePhrase`.
- `voice_game.pie` — a full game mapping: movement, menus, mouse buttons, `toggle()`, `KeepDown`, and `wait` sequences.

Press F5 to run a script, F6 to stop, F7 to check it for errors without running it.

## User manual

`docs\DarkPIE User Manual.pdf` is the end-user guide: the script language, speech, keyboard, mouse, controllers, MIDI/OSC, and troubleshooting. It is generated from `docs\_build_manual.py` and committed so a clone has it; rebuild it after editing the script:

```
python -m pip install fpdf2
python docs/_build_manual.py
```
