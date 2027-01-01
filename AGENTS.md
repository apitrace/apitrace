# apitrace

Tools to trace, replay, inspect and edit OpenGL, Direct3D and DirectDraw calls.
C++17, with Python 3 scripts that generate much of the C++ at build time, and an
optional Qt GUI (`qapitrace`).

## Build and test

Submodules are required: `git submodule update --init --recursive`.

Linux, the same way CI does it (build in `build/linux`, then run all tests
inside a headless Weston/Xwayland session):

    ci/build-linux.sh

The packages it needs are listed in the `ubuntu64` job of
`.github/workflows/build.yml`.  Once configured:

    cmake --build build/linux
    ci/headless.sh cmake --build build/linux --target check
    ci/headless.sh ctest --test-dir build/linux --output-on-failure -R <regex>

Alternatively, use the presets in `CMakePresets.json`, which build in
`build/<preset>`: `dev`, `coverage` (gcov), or `sanitize` (ASan and UBSan):

    cmake --preset dev
    cmake --build --preset dev
    ci/headless.sh ctest --preset dev -j$(nproc)

Those presets and `ci/build-mingw.sh` fail on compiler warnings, except on CI.
To disable it, use `cmake --preset dev -DCMAKE_COMPILE_WARNING_AS_ERROR=OFF` or
`WERROR=0 ci/build-mingw.sh`.  It needs CMake 3.24.

After testing with `coverage`, `ci/coverage-report.sh build/coverage` reports it, as
`COVERAGE=1 ci/build-mingw.sh` does.  CI shows both on the run's Summary page.

* `check` only builds the unit tests before running ctest, so build everything
  first.
* Without `-DENABLE_TESTS=1` only the unit tests are built and run.
* Tests that open windows need a display, hence `ci/headless.sh`.

Windows:

* `ci/build-mingw.sh [TARGET...]` cross-compiles from Linux and runs the tests
  with WINE, by default with llvm-mingw's Clang, which it downloads.  The GCC
  targets, `mingw32` and `mingw64`, need mingw-w64 13 or later.  See the
  script's header for targets and options.
  `SANITIZE=1 ci/build-mingw.sh x86_64-w64-mingw32-clang` tests with ASan and
  UBSan, including the Direct3D code.
* `ci\build-msvc.ps1` builds natively with Visual Studio.

Changes to Direct3D code aren't compiled at all by the Linux build, so use one of
these.  See also `docs/INSTALL.markdown` and `ci/README.md`.

## Layout

* `specs/`: Python description of the APIs (types, functions, interfaces).
* `dispatch/`: generates the code that loads and calls the real API.
* `wrappers/`: generates the tracers (`glxtrace.so`, `d3d11.dll`, ...).
* `retrace/`: generates the replayers, plus the state dumping code.
* `helpers/`: sizes of arrays and blobs, used by tracers and replayers.
* `lib/`: common code: `trace` (trace file reading, writing and model), `os`,
  `image`, `guids`, `highlight`, `json`, `ubjson`.
* `cli/`: the `apitrace` command; `scripts/`: Python scripts it runs.
* `inject/`: DLL injection on Windows.
* `frametrim/`: `gltrim`, which trims OpenGL traces to a few frames.
* `gui/`: `qapitrace`.
* `tests/`: application and command line tests, see `tests/README.markdown`.
* `tools/`: tools for development, which aren't installed.
* `thirdparty/`: submodules and bundled sources.

To change generated code, change the spec or the generator, never the output
in the build directory.  `docs/HACKING.markdown` describes the architecture.

## Tests

* Unit tests are `*_test.cpp` files next to the code, added with `add_gtest`.
* Application tests are in `tests/apps/<api>/`.  Each `<name>.ref.txt` there is a
  test: its `//!` header names the program and arguments, the rest is the
  expected trace.  `<name>.ref.<call>.png` and `.json` are the expected images and
  state.  Rerun CMake after adding one.  See `tests/apps/README.markdown`.
* `*.trace` files are ignored by git, so new ones need `git add -f`.

CI also runs `ruff check` on the Python code and `actionlint -shellcheck=` on the
workflows.  Both only look for bugs, not style.

`ci/clang-tidy.py` looks for bugs in the C++ code, and only runs manually.  Use
`--since REV` to skip findings in old code, as most aren't bugs.

The `codeql` workflow only runs manually (`gh workflow run codeql.yml`), and takes hours.

Run 3rd-party Linux applications, e.g., to reproduce an issue, and replay their traces,
with `tools/linux-sandbox.py`, which only gives them access to the current directory.
Use `tools/wine-sandbox.py` for Windows ones, with WINE.

## Updating dependencies

These run periodically.  Those with a workflow can also be started with
`gh workflow run <name>`:

* Renovate (`renovate.yml` and `renovate.json`) opens PRs for new releases of the
  submodules that have a `branch` in `.gitmodules`, and of llvm-mingw, Mesa and
  vkd3d-proton, with their checksums.
* Dependabot (`.github/dependabot.yml`) opens PRs for the GitHub actions, and for
  the submodules of projects that make no releases.
* `ci/check-updates.py` (`check-updates.yml`) reports the rest, and security
  advisories, in the "Dependency updates" GitHub issue.  Make one commit for
  each, on a branch, and let CI test it.

When updating:

* Update `thirdparty/<name>.cmake` for any source files added or removed.
  Renovate doesn't, but leaves alone its branches that have others' commits.
* Test the compression libraries (brotli, snappy, zlib and zstd) by reading
  traces compressed with the previous versions.
* Closing a Renovate PR without merging skips that version.
* DXVK, in `ci/build-mingw.sh`, stays at version 2.
* To update Renovate itself, change its version and digest in `renovate.yml`, and
  try it as below.  Check its log, as it may succeed even if updates fail.

`renovate.json` has regular expressions that match the versions and checksums in
`ci/`, so change both together.  To try changes to it, push a branch where:

* something is pinned to an older version;
* `renovate.yml` also runs on pushes to that branch;
* its Renovate step sets `RENOVATE_BASE_BRANCH_PATTERNS` to `["<branch>"]`, and
  `RENOVATE_USE_BASE_BRANCH_CONFIG` to `merge`, as otherwise Renovate reads the
  configuration from `main`, and opens the PRs against it.

With `RENOVATE_DRY_RUN=full` it only logs what it would do, without opening PRs.

## Conventions

* Follow the coding style and commit policy in `docs/HACKING.markdown`, and
  otherwise the surrounding code.
* All tools must keep handling old traces.
* Traces are trusted input, see `docs/SECURITY.md`.  A malicious trace can always
  exploit the graphics APIs when replayed, so don't treat what one could do as a
  vulnerability, nor add checks just to guard against it.  Crashes with traces
  from real applications, or truncated ones, are bugs to fix.
* Tracing must be robust: no non-standard assumptions about the application, and
  care with invalid parameters and multiple threads.
* To record something that no existing call describes, add a new fake call, such as
  `trace::fakeVirtualAlloc`.  Don't give another meaning to an existing one, such
  as `malloc`, neither when tracing nor when replaying.
* Make new fake calls future proof, as traces outlive the code, and what they lack
  can't be recovered.  Name them after the real function, with all its parameters,
  also in the C++ helper, even those that replay doesn't need yet.  Pass actual
  values, inferred if need be, and a neutral one, such as `NULL`, for what can't be
  known.  Replay should use the recorded values, or warn when it can't.
* Keep API specific code out of the generators that several APIs share, such as
  `wrappers/dlltrace.py` and `retrace/dllretrace.py`.
* `wrappers/d3d8trace.py` and `wrappers/d3d9trace.py` duplicate code on purpose.
  Make the same change to both, in the same place and with the same text as far as
  possible, so that they line up when compared side by side.
* One concern per commit.  Subjects are `component: Sentence.`, for example
  `retrace: Warn about ...`; the body explains why.
* Don't edit the sources in `thirdparty/`, other than to update them from upstream.
