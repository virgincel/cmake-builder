#include "core/Guide.h"

namespace cmb {

const QList<GuideTopic> &guideTopics()
{
    static const QList<GuideTopic> topics{
        // ----- Basics ---------------------------------------------------------
        {"cmake", "Basics", "What is CMake?", 1,
         "C and C++ code must be compiled before it can run, and every compiler and system does "
         "that differently. CMake reads one description of your project, the file "
         "CMakeLists.txt, and creates the right build instructions for each computer.",
         "Open your project folder, check the settings, then press \"Generate CMakeLists.txt\". "
         "The preview on the right shows exactly what will be written.",
         "cmake -S . -B build      # prepare (\"configure\")\n"
         "cmake --build build      # compile"},
        {"project", "Basics", "Project name, version and description", 1,
         "A label for your whole project. The version is numbers separated by dots, such as "
         "1.2.0.",
         "Fill in the boxes on the Project page. Names cannot contain spaces.",
         "project(MyGame VERSION 1.0.0 DESCRIPTION \"A small game\" LANGUAGES CXX)"},
        {"standard", "Basics", "C and C++ standards", 1,
         "The language has editions, such as C++17 or C++20. Newer editions add features but "
         "need a newer compiler. C++17 is a safe choice.",
         "On the Project page tick the languages you use and pick an edition for each. "
         "\"Require this standard\" stops the build on a compiler that is too old instead of "
         "silently using an older edition. \"Compiler extensions\" allows features that only "
         "some compilers have; C code using POSIX functions often needs it.",
         "set(CMAKE_CXX_STANDARD 17)\nset(CMAKE_CXX_STANDARD_REQUIRED ON)\n"
         "set(CMAKE_CXX_EXTENSIONS OFF)"},
        {"minimum", "Basics", "Minimum CMake version", 1,
         "The oldest CMake program that may read your file.",
         "Leave it at 3.16 unless you know you need something else. The app raises it "
         "automatically when a setting needs a newer version.",
         "cmake_minimum_required(VERSION 3.16)"},
        {"compileCommands", "Basics", "compile_commands.json", 1,
         "A list of how each file is compiled. Code editors read it to offer accurate "
         "autocomplete and error highlighting.",
         "Keep the box ticked on the Project page. It does not change your program. Only some "
         "build tools (Makefiles and Ninja) create the file.",
         "set(CMAKE_EXPORT_COMPILE_COMMANDS ON)"},

        // ----- What you build -------------------------------------------------
        {"executable", "What you build", "Program (executable)", 1,
         "Something you can run. It needs exactly one function called main().",
         "Choose \"Program\" as the type on the Targets page.",
         "add_executable(MyApp src/main.cpp)"},
        {"staticLib", "What you build", "Static library", 1,
         "Reusable code (.a or .lib) that is copied into each program using it.",
         "On the Targets page choose \"Static library\" as the type.",
         "add_library(MyLib STATIC src/mylib.cpp)"},
        {"sharedLib", "What you build", "Shared library", 1,
         "Reusable code in a separate file (.so or .dll) loaded when the program runs.",
         "On the Targets page choose \"Shared library\". The app also adds the setting Windows needs so that your "
         "functions can be used from outside. Global variables still need "
         "__declspec(dllexport) on Windows.",
         "add_library(MyLib SHARED src/mylib.cpp)"},
        {"headerOnly", "What you build", "Header-only library", 1,
         "A library made only of header files. There is nothing to compile.",
         "On the Targets page choose \"Header-only library\" and add your include folder on the Files page.",
         "add_library(MyLib INTERFACE)\ntarget_include_directories(MyLib INTERFACE include)"},
        {"multipleTargets", "What you build", "Several programs and libraries", 1,
         "One project can build many things, for example a game plus its engine library. Each "
         "one is called a target.",
         "On the Targets page press \"Add library\" or \"Add program\". Each new target gets a "
         "folder with its own name, and files in it belong to that target only. Pick the target "
         "at the top of the Files page to see its files. With several programs, choose which one "
         "\"Build and Run\" starts on the Build page. Renaming a target does not rename its "
         "folder. Removing a target keeps its files, and a target that searches the folder "
         "above will then include them.",
         "add_library(Engine STATIC engine/engine.cpp)\nadd_executable(Game src/main.cpp)"},
        {"linking", "What you build", "Using one library from another (linking)", 1,
         "Linking lets a program or library call the code of a library. The library's include "
         "folders come with it, so #include works.",
         "On the Targets page select the program, then tick the library under \"Uses these "
         "libraries\". For a library you can also choose whether to pass it on (PUBLIC) to "
         "whatever uses that library. Pass it on if the library's own header files include it; "
         "otherwise keep it private.",
         "target_link_libraries(Game PRIVATE Engine)\ntarget_link_libraries(Engine PUBLIC Math)"},

        // ----- Files ------------------------------------------------------------
        {"sources", "Files", "Choosing source files", 1,
         "CMake only compiles the files it is told about.",
         "On the Files page:\n"
         "• Automatic: the app searches your folders.\n"
         "   - With \"Pick up new files without generating again\" ticked, CMake also searches "
         "on every build, so new files just work. A stray file gets compiled too, which is why "
         "the CMake authors prefer a written list.\n"
         "   - Unticked, every file is listed in CMakeLists.txt. Generate again after adding "
         "or removing files.\n"
         "• Manual: only the files you add.\n"
         "Untick a file to leave it out. Folders named build, out and hidden folders are "
         "never searched.",
         "file(GLOB_RECURSE PROJECT_SOURCES CONFIGURE_DEPENDS src/*.cpp)"},
        {"includes", "Files", "Include folders", 1,
         "Where the compiler looks when your code says #include \"something.h\".",
         "Add folders on the Files page. A folder called include is added for you.",
         "target_include_directories(MyApp PRIVATE include)"},

        // ----- Building ----------------------------------------------------------
        {"configure", "Building", "Configure, build and clean", 2,
         "Configuring lets CMake check your compiler and prepare the \"build\" folder. Building "
         "compiles. Cleaning deletes compiled files so the next build starts from scratch.",
         "Use the buttons in the second toolbar. \"Build\" configures first when needed and uses "
         "the CMakeLists.txt on disk. \"Generate + Build\" writes that file first. "
         "\"Files at once\" sets how many files are compiled at the same time.",
         "cmake -S . -B build\ncmake --build build\ncmake --build build --target clean"},
        {"run", "Building", "Running your program", 2,
         "Starts the program you built. It runs from the project folder, so it can open files "
         "there with short names.",
         "Press \"Build and Run\" (F5). Its output appears on the Build page, and you can type "
         "input in the box underneath. In C, call fflush(stdout) after printing a question, or "
         "it may not appear before the program waits. \"Stop\" ends it.",
         ""},
        {"buildType", "Building", "Debug and Release", 2,
         "Debug builds keep information for finding mistakes and run slowly. Release builds "
         "are optimised and fast.",
         "Pick a build type on the Build page. Use Debug while writing code and Release for the "
         "copy you give to others.",
         "cmake -S . -B build -DCMAKE_BUILD_TYPE=Release\ncmake --build build --config Release"},
        {"generators", "Building", "Compilers and generators", 2,
         "The compiler turns code into a program (GCC, Clang, Microsoft C++). The generator "
         "chooses the tool that runs the compiler (Ninja, Make, Visual Studio).",
         "\"Default\" is right for most people. Only compilers and tools found on this computer "
         "are listed. Visual Studio generators pick their own compiler. To use Microsoft's "
         "compiler with Ninja, start this app from a \"Developer Command Prompt\". These "
         "choices are saved for this computer only, in cmakebuilder.user.json.",
         "cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=clang++"},
        {"extraArgs", "Building", "Extra CMake options", 2,
         "Anything else to hand to CMake when configuring, mostly -DNAME=VALUE settings.",
         "Type them on the Build page. Put quotes around values containing spaces. CMake remembers "
         "a setting after you remove it here; delete the build folder to make it forget.",
         "cmake -S . -B build -DMY_OPTION=ON"},
        {"definitions", "Compiler settings", "Preprocessor definitions", 1,
         "Switches your code can test with #ifdef, or values it can use by name.",
         "On the Targets page type one per line, such as USE_LOGGING or MAX_PLAYERS=4. They "
         "apply to the selected target only. For a header-only library they apply to whatever "
         "uses it.",
         "target_compile_definitions(MyApp PRIVATE USE_LOGGING=1)"},
        {"options", "Compiler settings", "Warnings and compiler flags", 1,
         "Warnings point at code that compiles but is probably wrong. Flags are other "
         "instructions for the compiler.",
         "On the Targets page choose how many warnings the selected target shows. \"Extra "
         "compiler flags\" is for anything else, such as -ffast-math. A flag usually works with "
         "one family of compilers only: GCC and Clang flags start with -, Microsoft's with /.",
         "target_compile_options(MyApp PRIVATE -Wall -Wextra)"},
        {"findPackage", "Dependencies", "Installed libraries (find_package)", 4,
         "Uses a library made by other people that is already installed on the computer. CMake "
         "finds where it is, so your project works on computers that keep it elsewhere.",
         "On the Libraries page press \"Add library…\". Well-known libraries are at the top, "
         "followed by everything found installed; type to search. The app fills in the names "
         "and lets the selected target use it. \"Components\" picks parts of a large library. "
         "Everyone who builds your project needs the library installed, with its development "
         "files (on many Linux systems a package ending in -dev or -devel).",
         "find_package(SDL3 REQUIRED)\ntarget_link_libraries(MyApp PRIVATE SDL3::SDL3)"},
        {"linkNames", "Dependencies", "The names to link", 4,
         "A library offers one or more named parts, usually written Library::part. Linking a "
         "part gives your target its code and its headers.",
         "Ready-made entries fill this in. For other installed packages press \"Look up what it "
         "offers\" and tick what you need; the library's documentation says which. For a "
         "download the names are only known from its documentation.",
         "target_link_libraries(MyApp PRIVATE OpenSSL::SSL OpenSSL::Crypto)"},
        {"pkgConfig", "Dependencies", "pkg-config libraries", 4,
         "Many Linux libraries describe themselves to a tool called pkg-config instead of CMake.",
         "They appear in the \"Add library…\" list marked (pkg-config). Choose a CMake package "
         "instead when both exist, because pkg-config is rarely present on Windows.",
         "find_package(PkgConfig REQUIRED)\n"
         "pkg_check_modules(gtk4 REQUIRED IMPORTED_TARGET gtk4)\n"
         "target_link_libraries(MyApp PRIVATE PkgConfig::gtk4)"},
        {"fetchContent", "Dependencies", "Downloaded libraries (FetchContent)", 4,
         "Downloads a library's source code while configuring and builds it with your project. "
         "Nobody has to install it first.",
         "In \"Add library…\" press \"Download it\", or use \"Download from an address\" with a "
         "git address and a version tag (or the address of a .tar.gz or .zip). The first build "
         "needs the internet and takes longer. Only download from sources you trust: their "
         "build instructions run on your computer. The files stay in the build folder.",
         "include(FetchContent)\nFetchContent_Declare(fmt\n"
         "    GIT_REPOSITORY https://github.com/fmtlib/fmt.git\n    GIT_TAG 12.1.0)\n"
         "FetchContent_MakeAvailable(fmt)"},
        {"manualLibrary", "Dependencies", "A library added by hand", 4,
         "For a library you only have as files: a folder of headers and a library file.",
         "On the Libraries page press \"Add files by hand\". Put the files inside your project "
         "folder if others should be able to build it. A system library can be named alone, "
         "such as m or ws2_32. A library file works on one kind of system only.",
         "target_include_directories(MyApp PRIVATE \"${CMAKE_CURRENT_SOURCE_DIR}/libs/include\")\n"
         "target_link_libraries(MyApp PRIVATE \"${CMAKE_CURRENT_SOURCE_DIR}/libs/libfoo.a\")"},
        {"platforms", "Platforms", "Windows-only and Linux-only parts", 5,
         "Some code and libraries work on one system only. CMake can include them just there.",
         "• Files and folders: on the Files page, select them and pick \"Windows only\" or "
         "\"Linux only\". For a folder, add it under \"Folders to search\" first; new files in "
         "it then follow along.\n"
         "• Settings: at the bottom of the Targets page, pick a system and add its libraries "
         "(for example ws2_32 for networking on Windows), definitions or flags.\n"
         "• Outside libraries: on the Libraries page set \"Use on\".",
         "if(WIN32)\n    target_link_libraries(MyApp PRIVATE ws2_32)\nendif()"},
        {"toolchain", "Platforms", "Building Windows programs on Linux", 5,
         "This is called cross-compiling: making a program for a different system than the one "
         "you are on. A toolchain file tells CMake which compiler to use for it. Here the "
         "compiler is MinGW-w64, which must be installed.",
         "On the Build page set \"Build for\" to Windows. The app writes "
         "cmake/windows-mingw.cmake and builds in the build-windows folder, so your normal build "
         "is untouched. \"Build and Run\" starts the .exe with Wine if it is installed. "
         "Libraries must exist in a Windows (MinGW) version; downloaded ones usually work. "
         "Wine is not Windows, so try the program on real Windows before giving it away. "
         "An edited toolchain file is left as you wrote it.",
         "cmake -S . -B build-windows -DCMAKE_TOOLCHAIN_FILE=cmake/windows-mingw.cmake"},
        {"presets", "Platforms", "Presets", 5,
         "Saved sets of build settings, in CMakePresets.json, that code editors and other "
         "people can pick by name.",
         "Tick \"Write CMakePresets.json\" on the Project page and generate. You get debug and "
         "release, plus windows-debug and windows-release for building Windows programs on "
         "Linux. Using them needs CMake 3.21 or newer. The app's own Build buttons do not use "
         "them.",
         "cmake --preset release\ncmake --build --preset release"},
        {"import", "Existing projects", "Importing a CMakeLists.txt", 6,
         "Reads a CMakeLists.txt that already exists, so you can keep working on it here.",
         "Open a folder that has one and choose \"Read it\", or use File > Read CMakeLists.txt "
         "again. The file is only read, never run. Whatever has no setting in the app is kept "
         "word for word and shown on the Project page; it may move, so check that it still "
         "works. Targets made by functions or loops are not shown. When you generate, choose "
         "\"Back up and replace\" to keep your old file.",
         "# >>> Kept from your CMakeLists.txt\ninstall(TARGETS MyApp)\n"
         "# <<< End of kept code (after the targets)"},
        {"install", "Sharing and extras", "Install and packaging", 7,
         "Puts your finished program, and whatever it needs, into one archive file (.tar.gz on "
         "Linux, .zip for Windows) that you can give to other people.",
         "On the Project page tick \"Let this project be packaged\". List the folders and files "
         "your program reads while running, such as assets; they are placed next to it, in the "
         "bin folder. Choose the Release build type, then press \"Make package\". The file "
         "appears in build/packages. On the Targets page you can leave a target out. A library "
         "installed on your computer is not put in the package, so whoever gets it needs that "
         "library too. Open the program from its bin folder so that it finds those files.",
         "include(GNUInstallDirs)\ninstall(TARGETS MyApp RUNTIME DESTINATION "
         "${CMAKE_INSTALL_BINDIR})\ninclude(CPack)"},
        {"switches", "Sharing and extras", "On/off switches (options)", 7,
         "A yes-or-no choice made when the project is built, for example whether to include "
         "extra debugging messages.",
         "On the Project page press \"Add switch\" and give it a name such as SHOW_FPS. "
         "\"On\" is its value unless someone chooses otherwise. With \"#ifdef\" ticked your "
         "code can test it. Others can change it without this app, with -DSHOW_FPS=ON or OFF. "
         "The app's own Build buttons use what is ticked here.",
         "option(SHOW_FPS \"Show frames per second\" OFF)\nif(SHOW_FPS)\n"
         "    add_compile_definitions(SHOW_FPS)\nendif()"},
        {"customCommands", "Sharing and extras", "Your own commands", 7,
         "Runs a program of your choice as part of building, such as a script that makes a "
         "source file, or a copy of your pictures to the build folder.",
         "At the bottom of the Targets page type one command per line. They run in the project "
         "folder. \"After building\" commands only run when the target had to be rebuilt. "
         "&&, | and > do not work; put each command on its own line. To work on Windows and "
         "Linux alike, use CMake's own tools, as below. A command does what you type, so be "
         "careful with other people's projects: building runs their commands.",
         "cmake -E copy_directory assets build/assets\ncmake -E touch built.txt\n"
         "cmake -E copy $<TARGET_FILE:MyApp> copy-of-my-app"},
        {"testing", "Advanced", "Tests", 9,
         "Small programs that check your code still works.",
         "The app has no settings for tests. Test lines in a CMakeLists.txt you import are kept as they are.",
         "enable_testing()\nadd_test(NAME unit COMMAND mytests)"},
    };
    return topics;
}

} // namespace cmb
