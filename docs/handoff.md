# Handoff: the engine at 1.0.0-rc.1

**Status:** written for 1.0.0-rc.1 (October 2026), when development of Serval Engine passes to a new team. It is the starting point for that team: where things are, what state they are in, what is promised, and what to do next. Everything decision-relevant is in this repository; nothing depends on conversations or files outside it.

## What this is

Serval Engine is the MIT-licensed C runtime for Game Boy Advance games, built on libtonc, with a web target that runs the same code compiled to WebAssembly. Its main consumer is Studio Advance, a separate, closed-source editor that emits the engine's data formats and bytecode and pins an engine release per game project ([overview.md](overview.md#relationship-to-studio-advance), [releases.md](releases.md)). The engine must never depend on, or describe the internals of, the editor.

## Read first

1. [README.md](../README.md): features and a quick start.
2. [docs/README.md](README.md): the map of the design docs. Each opens with a **Status** line; the docs are the source of truth for design.
3. [development.md](development.md): requirements, building, tests, benchmark, memory use, style, planned API, the site, CI/CD and releases. `tools/setup-dev.sh` installs every tool at CI's versions on Linux.
4. [api-freeze.md](api-freeze.md): what 1.0 promises, what is declared but not implemented, and why.
5. [`CLAUDE.md`](../CLAUDE.md): the conventions and hard constraints in one page (written for AI assistants, and accurate for people).
6. [open-questions.md](open-questions.md): decisions made and still open; [api-freeze.md](api-freeze.md#caveats-that-remain) lists the API caveats that remain.

## State at rc.1

- **Implemented:** see the README's feature list and each doc's status line, and what integrating Studio Advance's object system added before the tag: body properties and kinematic bodies for scripts, `vm_object_of`, a larger event queue, field names reserved for later properties, the engine's function names reserved in scripts ([api-freeze.md](api-freeze.md#what-the-freeze-did-100-rc1)). Added since the tag, as new API: the pixel surface ([surface.md](surface.md)), the engine's first step into 3D, and the music's position (`music_position()`, `music_ticks()`, [audio.md](audio.md#position)), for the `rhythm` example. Fifteen examples ([examples-roadmap.md](examples-roadmap.md)), each with a header comment saying what correct looks like; the website's gallery runs them in the browser.
- **Declared, not implemented (planned API):** no name in this version. `debug_break()` (`debug.h`), the debug link's script breakpoint, was declared planned after the tag (2026-10-10) so that its name was reserved in scripts from 1.0, and is implemented since, with the debug link's VM part ([debug-link.md](debug-link.md#script-breakpoints)). 1.0.0-rc.1 declared 37 names as planned (the table in [api-freeze.md](api-freeze.md#planned-in-1x-declared-now)), and since the tag every row has been implemented ahead of 1.0.0 and is marked so there: runtime sprite tiles, palette writes, alpha blending, streamed sprite groups, raster effects, the PSG wave channel ([audio.md](audio.md#wave-channel)), the sound bank, tracker music and sampled sound effects ([audio.md](audio.md#maxmod-blocksds)), LZ77-compressed sprites and tilesets ([sprites.md](sprites.md#lz77-compression)), and ladders and floor slopes ([tilemaps.md](tilemaps.md#floor-slopes)). The mechanism stays for names planned later: `tests/planned/` lists them and the `planned_api` test checks that each warns (and checks a fake planned function and constant of the tests' own, `tests/planned/fake.h`, so it checks something even in a version with no planned name).
- **Open:** [open-questions.md](open-questions.md)'s unchecked items: real-cartridge save testing, and the capture tool for screenshot tests. The debug link, protocol 1.0 and mailbox v1 ([debug-link.md](debug-link.md)), is built in full, the mGBA fork (F1, `serval-emu`, 2026-10-31) included: the PC maps, the agent's core and its VM part (breakpoints, stepping, contexts and frames, faults, `debug_break()`), hot reload with plans, the GBA's and the web page's ends, the fork, and `tools/svlink.py` for both.

## From rc.1 to 1.0.0

1. Studio Advance integrates against 1.0.0-rc.1: it emits the ROM data formats, assembles or compiles scripts, and runs the examples' kinds of games.
2. Fix what integration finds. Breaking changes are still allowed before 1.0.0, but each needs a reason from that integration and a line in the release notes; prefer additive fixes.
3. Tag 1.0.0 ([releases.md](releases.md), [development.md](development.md#cicd)). From then on, the compatibility promise in [releases.md](releases.md#versioning) holds: breaking changes need a major version.

Every feature 1.0.0-rc.1 declared as planned is implemented, and so is `debug_break()`, declared since: no name is planned now. Features declared later as planned get implemented in minor versions, following [development.md](development.md#planned-api).

## What the editor relies on

These are the shared contracts. Changing any of them is a cross-repository change and, after 1.0.0, a major version unless it is additive under the data-format rule ([releases.md](releases.md#versioning)):

- the ROM data formats: `SpriteAsset`, `SpriteGroup`, `SpritePiece`, `Tileset`, `Metatile`, `MapLayer`, `PsgSound`, `PsgSong`, `Path` and their flags ([sprites.md](sprites.md#rom-data-format), [tilemaps.md](tilemaps.md), [audio.md](audio.md), [runtime-systems.md](runtime-systems.md#paths)); the editor writes them with designated initializers;
- the VM blob format, opcodes, SYS calls and properties ([vm.md](vm.md)), which the editor also emits;
- the Lua subset and `tools/svlua.py`'s command line ([lua.md](lua.md)); `tools/svm.py`'s command line and listing syntax ([vm.md](vm.md#tools));
- `serval.json` ([releases.md](releases.md#manifest)), whose `toolchain.mmutil` names the `mmutil` that builds sound banks for the engine's Maxmod, and the release zip's layout ([releases.md](releases.md#release-contents));
- the sound bank: opaque, built by that `mmutil` from the project's modules and WAVs, its header's `MOD_*` and `SFX_*` numbers the IDs `music_play()` and `sfx_play()` take ([audio.md](audio.md#sound-bank));
- the CMake functions `serval_add_rom()`, `serval_add_script()`, `serval_add_soundbank()` and `serval_add_lz77()` (`cmake/Serval.cmake`), all but the sound bank's checked from outside the tree by `tests/consumer/` and `tools/check-consumer.sh`;
- the debug link: protocol 1.0 and mailbox v1 ([debug-link.md](debug-link.md)), implemented in part (its status line says which steps); its minors come with engine minors, a breaking change only with a major ([releases.md](releases.md#versioning)), and the editor's mGBA fork serves the mailbox of every engine the editor supports; the registers 0x04FFF800-0x04FFF80F ([core-api.md](core-api.md#hardware-the-engine-uses)); `debug_break()`.

## Things that are easy to get wrong

- **Every loader refuses values it does not understand**, and warns once. A loader that ignored an unknown bit would let a later version change what existing data means ([api-freeze.md](api-freeze.md#principles)).
- **Hardware claims are API.** The engine's timers, DMA channels, interrupts and VRAM are listed in [core-api.md](core-api.md#hardware-the-engine-uses); claiming another one is a breaking change.
- **The debug link's agent exists only in debug builds and costs no IWRAM** ([debug-link.md](debug-link.md#what-debug-builds-add)): ROM, the mailbox and the scratch in EWRAM, a poll in `frame_end()`; release builds have none of it (CTests `link_map_hello` and `link_map_fireflies` check both, and `svlink_e2e` that a release page has none of the link). Keep it that way: a debug build that needed more IWRAM than release would stop games near the limit from debugging.
- **The interpreter stays in ROM by default through 1.x** ([vm.md](vm.md#where-the-interpreter-runs)): moving it into IWRAM, in a minor version, would break the links of games near the IWRAM limit, scripted games with tracker music first. Make it faster by cutting its fixed cost; IWRAM only as an opt-in.
- **A new VM property's Lua name starts with a reserved prefix** (`body_`, `spr_`, `path_`, ...; [lua.md](lua.md#reserved-names)), normally its C pool's name. Scripts can't have fields by those names; any other name would take over some script's own field.
- **Performance is measured, not guessed:** `tools/bench.sh` before and after, both numbers in the commit message, a row in [development.md](development.md#benchmark). IWRAM is 32 KB shared with games ([development.md](development.md#memory-use)).
- **The web build compiles `src/gba/` unchanged** onto virtual GBA hardware ([platforms.md](platforms.md#web)); keep GBA code free of inline assembly outside the guarded places.
- **Planned API:** `SERVAL_PLANNED` goes on functions and enumerators only; tests that name planned API on purpose define `SERVAL_NO_PLANNED_WARNINGS` before their first include.
- **Golden bytes:** the VM's worked example in [vm.md](vm.md) and `tools/svm_test.py` pin the blob format; the Lua difftest (`svlua_difftest`) runs each program under real Lua 5.4 with 32-bit integers and on the VM.
- **Licenses:** nothing linked into a ROM may impose more than light attribution on games ([licensing.md](licensing.md)); never ship Nintendo-owned material beyond the header logo the BIOS requires.
- **Maxmod runs beside the frame loop** ([audio.md](audio.md#frame-loop)): its VBlank part must stay first in the engine's VBlank handler, every call into it from the game's side goes between `enter()` and `leave()` (`src/gba/maxmod.c`), so the handler never mixes while the game is inside Maxmod, `music_*()` and `sfx_*()` reach Maxmod only through the table `audio_bank_set()` sets (`src/gba/sampled_audio.c`), so a game without a bank (every scripted game calls them) links none of it, and an update of the vendored Maxmod rechecks the internals the engine uses (`third_party/maxmod/VENDORED.md`). The web replaces only Maxmod's GBA mixer (`src/web/mixer.c`, a C port of `mixer_asm.s`, and `src/web/maxmod_mixer.c`, its interface; [audio.md](audio.md#web)): a Maxmod update rechecks that interface (`source/gba/mixer.h`, `source/core/mixer.h`, `mm_mixer_channel`) and that the assembly still mixes as the port does. The VM's engine calls must never wait for a frame: web pages tell Asyncify so (`serval_add_script()`). Every audio asset in the repository is made by `tools/make-example-audio.py`.
