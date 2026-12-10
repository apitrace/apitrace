# Branch guide

Result of the Dec 2026 branch cleanup. Personal reference, not committed.

`- [x]` = individually reviewed in a follow-up session and the decision is final; `- [ ]` = decided in the bulk pass only, not yet reviewed individually.

Naming: `wip-*` = exploratory work worth finishing; `tbd-*` = unclear, needs a manual or Claude-assisted second pass; hyphens only, no `/`.
Almost all of these are hundreds to thousands of commits behind master. "Finish" means rebase or cherry-pick the unique commits onto master (`git cherry master <branch>` lists them).

Recovery: deleted branches were tagged `archive-<name>` locally (never pushed; `git tag -l 'archive-*'`). Remote-only tips have `archive-origin-<name>`. A full bundle is at `~/apitrace-all.bundle` and the ref list at `~/apitrace-refs-backup.txt`.

## wip-* (preserved features)
- [ ] `wip-d3d12-juice-labs`: Independent second D3D12 effort (David McCloskey). Master's D3D12 came from the Joshua Ashton branch, not this one. Differs a lot in `specs/d3d12.py`, `specs/d3d12sdklayers.py`, `helpers/d3d12slab.hpp`; has GPU-address and descriptor resolvers, `OpenExistingHeapFromAddress` replay, minidump on crash, vkd3d compatibility. Needs a session to diff against master area by area and port what is better. On origin. Decided to pursue in a separate session; see `tasks/wip-d3d12-juice-labs.md`.
- [ ] `wip-ddraw-unions`: DDraw anonymous-union and GetDC/ReleaseDC retrace examples.
- [x] `wip-dmabuf`: EGL_MESA_dma_buf_export retrace (export/import with fd remapping) and OES_EGL_image_external, by Charmaine Lee (early 2023). Never a PR. Kept because **issue #925** (more `EGL_EXT_image_dma_buf_import` support) is still open: master's EGLImage replay (PRs #994/#997/#999/#1000) replays pixel snapshots via a fake `glTexImage2D`, ignores `eglCreateImageKHR`, and does not replay real dma-buf imports. Reply to #925 drafted in `~/apitrace-issue-925-reply.md` (not posted yet). If someone takes the dma-buf route: rebase, drop the parts master already handles.
- [ ] `wip-virtual-memory-regions`: OS virtual-memory based user-array tracing (28 commits). Related to `wip-memtrace-exception-handler`.
- [ ] `wip-memtrace-exception-handler`: Page-fault based memory tracking for D3D (latest of 3 iterations; ends with a MERGEME commit). On origin. Decided to pursue in a separate session; see `tasks/wip-memtrace-exception-handler.md`.
- [ ] `wip-d3d-profiling`: D3D retrace profiling (PR #476, closed, not in master). On origin. Decided to pursue in a separate session; see `tasks/wip-d3d-profiling.md`.
- [ ] `wip-autotrim`: Automatic trimming driven by specs. Overlaps `frametrim/`; decide whether still wanted.
- [ ] `wip-lz4-threaded-compression`: LZ4 and threaded compression. Trace-format compatibility risk; low priority. On origin. Decided to pursue in a separate session; see `tasks/wip-lz4-threaded-compression.md`.
- [ ] `wip-dlsym`: Intercept `dlsym` (master has `wrappers/dlsym.cpp`; review the remainder).
- [ ] `wip-dwm`: Internal DWM interfaces, elevate process, Windows 8 hacks (latest of v1/v2/v3).
- [ ] `wip-uwp`: Metro/UWP (Store app) tracing experiments (latest of v4–v6). Kept, important; one of its four commits (`OpenSharedResource` retrace) is already in master, the rest is not. On origin. See `tasks/wip-uwp.md`.
- [ ] `wip-vmwlog`: Log/markers and cross-port work (latest of 2). On origin. Decided to pursue in a separate session; see `tasks/wip-vmwlog.md`.
- [ ] `wip-egltrace-windows`: Build egltrace on Windows (ANGLE).
- [ ] `wip-std-string`: Replace snprintf usage with `os::String`. On origin. Decided to pursue in a separate session; see `tasks/wip-std-string.md`.
- [ ] `wip-comptr`: Move to `Microsoft::WRL::ComPtr`. Also has older CMake-version cleanup commits that master has since superseded. On origin. Decided to pursue in a separate session; see `tasks/wip-comptr.md`.
- [x] `wip-d3d11-create-device`: force the traced feature level when replaying `D3D11CreateDevice*` (plus exit on failure, debug-layer warning). Verified not in master; niche (cross-GPU replays). Kept at low priority. See `tasks/wip-d3d11-create-device.md`.
- [x] `wip-gl-object-names`: polymorphic `GLname*` types so `glObjectLabel`, `glLabelObjectEXT` and friends remap object names on replay. Inert in master until `retrace/retrace.py` generates a switch for polymorphics with a default type (probably why it stalled). Also on origin (same name). See `tasks/wip-gl-object-names.md`.
- [x] `wip-disassemble`: 2018 prototype that disassembled D3D shader bytecode inside the trace parser (wrong layer). To be redone as a pass on top of `apitrace fixup` (merged into master 2026-11-26) or as a dump-time option. Local only. See `tasks/wip-disassemble.md`.
- [x] `wip-wine-headers`: bundle Wine `d3d.h`/`d3d8.h` so MinGW needs less of the external `dxsdk/`. Only fixes `d3d8trace`; d3d9, ddraw, d2d1 and D3D12 headers are still missing even on mingw-w64 14. LGPL headers. Low priority. Local only. See `tasks/wip-wine-headers.md`.

## tbd-* (needs a second look)
None left.

## Left alone
- `fake_windows_7`: Windows 7 faking hack; deleted (local only, tagged `archive-fake_windows_7`, not pushed).
- `windows-xp` and `android` were demoted to **tags pushed to origin**: `archive-windows-xp` (tip `9bf72248`, includes the older local branch) and `archive-android` (tip `1cffb707`, already merged into master). Their branches were deleted locally and on origin. Restore with `git branch <name> archive-<name>`.
- [x] `apple-client-storage`, `dyld-interpose`: no plans to proceed; demoted to tags **pushed to origin** like `windows-xp`/`android`: `archive-apple-client-storage` (tip `274b702e`) and `archive-dyld-interpose` (tip `cb398755`). Branches deleted locally and on origin. Restore with `git branch wip-<name> archive-<name>`.
- [x] `d3d9-clamp`: 2014-15 prototype that clamps D3D9 caps/formats/MSAA in `d3d9trace` for portable traces (unconditional, Python 2, incomplete table). Master has only an opt-in DXGI analogue (`FORCE_D3D_FEATURE_LEVEL_11_0`). Demoted to tag **pushed to origin**: `archive-d3d9-clamp` (tip `40a6a35c`). Local only branch deleted; restore with `git branch wip-d3d9-clamp archive-d3d9-clamp`.
- Recent work, not reviewed here: `pr-1005`, `pr-1005-new`, `mingw-wine-wsl`, `cmake-opengl`, `extra-tests`, `origin/flaky-stress` (`origin/fixup` was merged into master).

## Deleted and why (all recoverable from `archive-*` tags)
- Merged or patch-identical in master: PR branches (#436, #477, #625, #827, #866, #923, #986, #550), `inject-dllmain`, `NV_read_depth_stencil`, `bug-3013876`, `instanced-user-arrays`, `issue-903`, `gh-downloads`, `github-actions`, `mesa-mr30417`, `anholt-zstd`, `speles-fix_bugs_for_dl`.
- [x] `codegen`: local copy of Konstantin Seurer's PR #965 (trace to C converter), 6 commits, equal to the PR's first 6 patches; the PR (`codegen-upstream2`, tip `125cb5f2`, open, conflicting) has 10 more. Deleted; use the PR (`git fetch origin pull/965/head`). Tag `archive-codegen` (tip `8a640d6f`), local only.
- [x] `d3d11on12`: early prototype of #981, already in master (was `wip-d3d11on12`).
- [x] `feature_surface_texture_msaa_resolve`: unsquashed history of `9ff44054`, already in master (was `wip-msaa-texture-unresolve`).
- [x] `ubuntu-arm64`: moved the Docker layer cache to ghcr.io; obsolete, master now uses buildx `type=gha` cache with no registry login (was `tbd-ubuntu-arm64`).
- [x] `dxcap`: hack to produce portable traces from Microsoft dxcap captures; dropped because the dxcap tool is deprecated (was `tbd-dxcap`).
- [x] `github-actions-package-artifacts`: interim CI WIP to always package/upload artifacts; master packages on every Actions run (`GITHUB_ACTIONS`) and uploads only for master pushes and tags (was `tbd-github-actions-package-artifacts`).
- [x] `wip-loop`: Jon Ashburn's parsed-call caching for `--loop`; superseded by master's `LastFrameLoopParser` (`lib/trace/trace_parser_loop.cpp`; 620399d3, 17042475). Deleted locally and on origin on 2026-12-04 with **no archive tag** (tip `4ab49b87`, still in `~/apitrace-all.bundle` as `refs/remotes/origin/loop`).
- [x] `wip-parallel-retrace`: parallel snapshotting (PR #391); main feature already in master as `c7f3b9b6` (`--snapshot-threaded`); the rest was WIP on `os::thread`, deprecated in 2021 (`f3306538`). Deleted locally and on origin on 2026-12-04 with **no archive tag** (tip `8ac86435`, still in `~/apitrace-all.bundle` as `refs/heads/parallel-retrace`).
- [x] `mesa-mr30417-wrappers-noload`: `RTLD_NOLOAD` instead of `RTLD_DEEPBIND` in `wrappers/glproc_egl.cpp`, plus a `glX*` lookup via libGL. Retrace half already in master. Tested egltrace/glxtrace (plain and under Waffle `x11_egl`/`glx` with eglretrace) on Mesa 25.2.8 with and without it: identical results, no benefit shown; `RTLD_NOLOAD` could fail if libEGL isn't loaded yet (was `tbd-mesa-mr30417-wrappers-noload`).
- Superseded iterations: `clamp-d3d9-v1`, `dwm-v1/v2`, `internal-interfaces`, `uwp-experiments-v4/v5`, `memtrace-exception-handler` (v1), `wine-headers` (v1), `vmwlog` (v1), `unified-glretrace*`.
- D3D12: `d3d12-Joshua-Ashton` (master is a rebase of it), `d3d12-jfonseca`, `d3d12-rebase` (content in master).
- Throwaway: `threaded-trace`, `ws-abstraction`, `wip-d3d9-warp`, `wip-d3d9ex`, `wip-hdc`, `hack-disable-dwm-composition`, `apex`, `inject-manifest`, `pbuffer-timecube`, `issue-730-debug`, `libbacktrace-mingw`, `duma`.
