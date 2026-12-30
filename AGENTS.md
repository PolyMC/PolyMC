Let this AGENTS.md also serve as traditional development pointers and directives.

These requirements may move at a later time if it proves fruitful for us.

Build dependencies are hermetic. All you should need are Qt and the JDK to
compile PolyMC. However the build system is designed to utilize packages from
your system by default if it finds them before deciding to build submodules.

### Strict C++20
For example, we have written and verified a std::expected alternative in
pmc/include/pmc/Result.h that fits our needs. We currently see no use case for 
C++23 and above.

### House rules
* Zero reinterpret_cast. No use case, use pmc/include/pmc/BitCast.h when appropriate.
* std::min, std::max, and std::clamp are banned. Use qMin / qMax / qBound instead.
* Exceptions are banned.
* Lambdas are completely banned - you may see how to avoid them in practice when reading the code.
* std::function is completely banned - you may see how to avoid them in practice when reading the code.
* Use Result.h where appropriate, the codebase should serve as example.
* Must respect the Qt hygiene rules as laid out in the CMakeLists.txt.
* If applicable, update CI to work with what you did. We are on GitHub, so you may find CI in `.github`, and most CI stuff is in `.ci`.
* Avoid writing useless one line helper functions.
* Avoid writing high cyclomatic complexity code.
* Test compilation with ENABLE_UNITY_BUILD=ON periodically; this will expose symbol and header issues. CI already has this enabled.
* When doing work, priorities are in this order: Correctness, safety, performance and simplicity.
* Qt 6.5 floor. Usage of newer Qt APIs and features is fine, however must version gate.
* GCC strictness. Obey -Wuseless-cast, -Wcast-align=strict.
* No warnings. Unless they are errata, there's probably a way to solve them.
* When doing UI/UX, keep DPI in mind. Explicit support is rarely needed, but may be required in some cases.
* When adopting 3rd party code, make sure the license is compatible and apply appropriate copyright notices for the author and the project. We are GPL-3.0-only.
* Your version of Clang may not currently support our clang-format / clang-tidy. However you may keep what is in them in mind when writing code.
* Don't edit upstream modules. However in reality in some radical scenario, we may need to vendor onto our GitHub, or start applying patch files via this repo. Again, radical scenario, don't do this.
* Calcifying on assumed architectures is not permitted. If somebody wants to compile this for DEC Alpha, given they've ported everything else, they should be free to do so.

### HOST.md
A root file specified in the .gitignore, it should serve as guidance about the specific user. You must read this, if it exists.
It should contain high signal content about the build environment, i.e. key file paths, what exists and what doesn't, critical user preferences that don't belong in this document, etc. For example, HOST.md may contain a path for Qt installations that aren't obvious like H:\Qt_6.11.1_x64, LAN / VLAN computers permitted for testing i.e. SSH, and other helpful items.

YOU MUST (yes, you) create or proactively update this document periodically so that later sessions are more effective. Do not include likely temporary information in this document.

### Tested compilers
What you see has been verified at one point to compile + run on the following:
* GCC 12.4 through GCC 16.2, between Linux, OpenBSD, FreeBSD and Windows,
* Clang 19.1.5 through Clang 24, between Linux, OpenBSD, FreeBSD and Windows,
* Visual Studio 2019 CL 19.29 through 2026 CL 19.53,
* Qt 6.5.11 through Qt 6.12.1

### Performance work
* Do not speculate about performance, recommend to profile the work first.
* Careful with caching eagerness. Caching is good, but sacrifices memory. See our HttpMetaCache code for what was a worthy trade off, anything outside of that is exceedingly unjustifiable.

### Ergonomics for YOU, the agent
Do not attempt to do large shell invocations. No, really - you think you can write a few hundred character one liner of Bash, PowerShell, inline Python, etc. without getting at least one or two mistakes? The correct action is to create temporary files and run them instead.

You should have a copy of the Qt source when working. If you don't, warn loudly once. Many bugs are caught with it in hand versus without. For example, if you don't already have some version of Qt, Qt 6.12 may be found here - and other versions have a similar folder structure: https://download.qt.io/archive/qt/6.12/6.12.1/single/qt-everywhere-src-6.12.1.tar.xz. If you are not equipped with the source, offer to download and check disk space first. A typical download, build and install may use upwards of 65GB - with WebView/WebEngine modules disabled. Once the build artifacts are deleted, the install should sit at 7GB tops.

### Rules for YOU, the agent
Adding onto something that seems like it could use a refactor? Maybe you think something has bugs while you're doing something? See something, say something.

### Building & testing
The CMakeLists.txt makes it obvious enough, it lays out a lot of high signal preferences, switches and capabilities of the code base. On all platforms, you should first reach for Ninja to maximize build performance - VS generators and UNIX Makefile are significantly slower even when multithreaded.
