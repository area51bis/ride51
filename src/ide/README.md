# ide — IDE services

The services of the RIDE51 IDE (02 §2): what the `ride51` application is
made of, above `ui` (which knows no IDE concept). C++98 subset (D-017).

Prefix (D-030): C++ types `IDE` (`IDEDocuments`), enum constants and
macros `IDE_`.

| Directory | Contents |
|-----------|----------|
| `editor/` | Text files for the editor (encodings and line endings, 04 §1, A-11), the editor page of a document, the documents of the IDE (new, open, save, close, files changed outside), going to declarations and back (IDENavigator, D-047), the recent files (IDERecentFiles) and the Structure panel (IDEStructurePanel, D-081) |
| `lang/` | Language services (D-041, D-046, D-047): languages by file name, the lexer driven by descriptors, the analysis of what names mean in C and C++ and of the headers they include, the index of declarations, and completion, documentation and declarations of names (IDEAssist) |
| `tools/` | External tools (D-042): what each one is, where it is and the catalog the IDE installs it from (IDETools), running a program in the background (IDEProcessRun); the tools manager (D-054): unpacking an archive (IDEToolArchive), installing and uninstalling (IDEToolInstall), what was installed (IDEToolManifest), the Platforms and tools dialog (IDEPlatformsDialog) |
| `build/` | Building (D-043, D-044, D-055): toolchain profiles (steps, options from the settings), what a build runs (IDEBuildPlan, from a project or a loose file), what the last builds made (IDEBuildRecord), diagnostics and their formats, the build engine (IDEBuild), the Output and Problems panels and the Build commands of the open project or the current document (IDEBuilder) |
| `debug/` | Running and debugging (D-050): the program's symbols (IDESymbols, readers by format), a session with the platform's emulator through the RIDE51 debug protocol (IDEDebugSession), the program's types and variables (IDEVariables), the CPU, Disassembly, Variables, Memory and Run panels, and the Run commands (IDEDebugger) |
| `config/` | Settings (05 §2, §3; D-053, D-055): the schema, the one definition of every setting (IDESettingsSchema); layers of settings and their resolution with each value's origin (IDESettings); each platform's global settings (IDEPlatformGlobals); a category's settings as a page of a dialog (IDESettingsPage) |
| `help/` | The help (D-090): a book and its format (IDEHelpBook), the books of data/help and the Z51 library's made from the library (IDEHelpZ51), where a name's topic is (IDEHelpLibrary), a place as rich text (IDEHelpPage), the Help panel (IDEHelpPanel) and the Help menu's commands (IDEHelp) |
| `workspace/` | Projects (D-053, D-055): the project and its file `ride51.json` (IDEProject); the open project, its active configurations and new projects (IDEWorkspace); the Project panel (IDEProjectPanel), the Project settings and New project dialogs, and the Project menu's commands (IDEProjectManager) |

