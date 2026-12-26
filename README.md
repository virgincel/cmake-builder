# CMake Builder

A desktop app that writes `CMakeLists.txt` for you, so you can build C and C++ projects
without learning CMake first. You pick the settings, watch the file appear in a preview, and
build and run from the same window.

Written in C++17 with Qt 6 Widgets.

## What it can do

- Make programs, static libraries, shared libraries and header-only libraries, several per
  project, and link them together.
- Find your source files for you, or use only the files you pick.
- Add outside libraries: installed packages, pkg-config, downloads, or files you have.
- Set warnings, definitions and compiler flags.
- Keep parts Windows-only or Linux-only, and cross-build Windows programs on Linux.
- Read an existing `CMakeLists.txt`, keeping the lines it has no setting for.
- Add on/off switches and your own build commands.
- Package your program as a `.tar.gz` or `.zip`.
- Explain each feature in plain words (the **Feature guide** page, or the **?** buttons).

Not included: settings for tests or for Qt projects.

## Platform support

| System | State |
|---|---|
| Linux | Developed and tested here |
| Windows | Meant to work, but **not yet built or tried** |

## What you need

To build the app:

- CMake 3.16 or newer
- A C++17 compiler (GCC, Clang or Microsoft C++)
- Qt 6.3 or newer (Widgets; the Test module only for the tests)

To use it, you also need CMake and a compiler installed. These are optional:

| Tool | Needed for |
|---|---|
| Ninja | Choosing Ninja as the build tool |
| git | Downloading libraries from git addresses |
| pkg-config | Libraries that are found that way |
| MinGW-w64 | Building Windows programs on Linux |
| Wine | Running those programs on Linux |

## Building

### Linux

    cmake -S . -B build
    cmake --build build
    ./build/cmake-builder

To open a project folder straight away:

    ./build/cmake-builder path/to/project

### Windows (Visual Studio)

These steps have not been tried yet. Change the Qt path to the version you installed.

    cmake -S . -B build -DCMAKE_PREFIX_PATH=C:/Qt/6.8.0/msvc2022_64
    cmake --build build --config Release
    C:\Qt\6.8.0\msvc2022_64\bin\windeployqt build\Release\cmake-builder.exe
    build\Release\cmake-builder.exe

`windeployqt` copies the Qt files the program needs next to it. For MinGW, use Qt's MinGW
path, add `-G Ninja`, and leave out `--config Release`.

## Using it

1. Press **Open or create project** and choose a folder. It may be empty, but it cannot be
   your whole home folder or a drive.
2. **Project:** set the name, version and language standard.
3. **Targets:** choose what to build. One program is set up for you.
4. **Libraries:** add outside libraries, if you need any.
5. **Files:** check which files are used. If there are none, press **Create a starter file**.
6. Press **Generate + Build**, then **Build and Run**.

The **Problems** box under the preview says what needs fixing. Double-click a line for help.

### Buttons

| Button | What it does | Shortcut |
|---|---|---|
| Open or create project | Choose the project folder | Ctrl+O |
| Save settings | Save your choices without writing `CMakeLists.txt` | Ctrl+S |
| Generate CMakeLists.txt | Write the file | Ctrl+G |
| Configure | Let CMake prepare the build folder | Ctrl+Shift+C |
| Build | Compile with the `CMakeLists.txt` on disk | Ctrl+B |
| Build and Run | Compile, then start your program | F5 |
| Generate + Build | Write the file, then compile | Ctrl+Shift+B |
| Make package | Put the program into one archive | |
| Clean | Delete compiled files | |
| Stop | Stop the build or your program | Shift+F5 |

### If you already have a CMakeLists.txt

Open the folder and choose **Read it**. Nothing on disk changes until you generate. A file
written or edited by hand is never replaced without asking; choose **Back up and replace** to
keep a copy.

Read the preview before you generate: not everything in a hand-written file can be turned
into settings, and kept lines may move.

### Files it adds to your project

| File | What it is | Share it? |
|---|---|---|
| `CMakeLists.txt` | The build description | Yes |
| `cmakebuilder.json` | Your project settings | Yes |
| `cmakebuilder.user.json` | Choices for this computer, such as the compiler | No |
| `CMakePresets.json` | Only if you tick it | Yes |
| `cmake/windows-mingw.cmake` | Only for Windows builds from Linux | Yes |
| `build/`, `build-windows/` | Compiled files | No |

People who only build your project need CMake, not this app.

### A word of care

Building a project runs code from it, including its own commands and downloaded libraries.
Only build projects you trust.

## Tests

    ctest --test-dir build --output-on-failure

The tests run real CMake builds and drive the window without showing it. Ones that need a
tool you do not have are skipped.

## Folder layout

    include/core, src/core   project model, file search, CMake generator, checks (no GUI)
    include/gui,  src/gui    the Qt Widgets interface
    tests/                   core tests and interface tests