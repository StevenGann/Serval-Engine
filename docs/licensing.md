# Licensing

**Status:** current. Licenses verified against upstream on 2026-10-04; Maxmod's and `mmutil`'s, from BlocksDS ([audio.md](audio.md#maxmod-blocksds)), against the vendored tag `v1.24.0-blocks` on 2026-10-09. Maxmod is linked into the ROMs of games that play tracker music or sampled sound effects.

## Engine

The runtime engine and bytecode VM are released under the **[MIT License](../LICENSE)**. It is linked into every game ROM, so the license must be permissive, attribution-light and impose no copyleft on games.

MIT was chosen over zlib for its familiarity and because it matches libtonc's license. zlib would require no attribution in games, but games owe notices for libtonc (and, when they play sampled sound, Maxmod) regardless, so it would only remove one entry from the notices file. That advantage would return only if the engine stopped using both libraries; relicensing later needs every contributor's consent.

Consequently, every dependency linked into the ROM must be compatible with that goal, and the obligations they place on games are listed below.

## What ends up in a game ROM

Verified against upstream on 2026-10-04 (Maxmod on 2026-10-09, at the vendored tag). Verbatim license texts for the libraries compiled into ROMs are in [`third_party/licenses/`](../third_party/licenses/).

| Component | Source | License | Obligation for a shipped game |
| --- | --- | --- | --- |
| Serval Engine | this repo | MIT | Include copyright and permission notice |
| libtonc | [gbadev-org/libtonc](https://github.com/gbadev-org/libtonc) | MIT (© 2005-2009 J Vijn) | Include copyright and permission notice |
| Maxmod (only in ROMs that call tracker music or sampled sound effects) | [blocksds/maxmod](https://github.com/blocksds/maxmod), BlocksDS's fork, tag `v1.24.0-blocks`, vendored in `third_party/maxmod/` ([audio.md](audio.md#maxmod-blocksds)) | ISC (© 2008-2009 Mukunda Johnson, 2021-2025 Antonio Niño Díaz, 2023 Lorenzooone) | Include copyright and permission notice |
| libgcc (compiler runtime, e.g. division helpers) | GCC | GPL v3 + GCC Runtime Library Exception | None: the exception covers code compiled by GCC |
| newlib (C library) | toolchain | Mix of BSD-style licenses per file | Mostly "reproduce notice in documentation"; avoid linking it (see below) |
| C runtime startup + linker script | Serval Engine (`src/gba/crt0.s`, `src/gba/gba.ld`) | MIT | Same as Serval Engine |
| Nintendo logo (ROM header, 0x04-0x9F) | Nintendo; written by `tools/gbafix.py` | Not licensed: Nintendo's trademark, for interoperability | None, but the GBA BIOS will not boot a cartridge without it ([Nintendo material](#nintendo-material)) |

The text layer's 8x8 font (`sys8`) comes from libtonc and is covered by its notice.

**Web builds** ([platforms.md](platforms.md#web)) contain the same engine and libtonc code, compiled by Emscripten, plus code Emscripten adds to every page:

| Component | Source | License | Obligation for a shipped game |
| --- | --- | --- | --- |
| Emscripten runtime (JavaScript glue, `emmalloc`) | [emscripten-core/emscripten](https://github.com/emscripten-core/emscripten) | MIT (or University of Illinois/NCSA) | Include copyright and permission notice |
| musl (C library routines such as `strlen`) | bundled with Emscripten | MIT | Include copyright and permission notice |
| compiler-rt (compiler runtime) | bundled with Emscripten | Apache 2.0 with LLVM Exception | None: the exception covers compiled code |

**Bottom line:** every game must include the notices of Serval Engine and libtonc (plus Emscripten and musl for web builds). The tooling should therefore generate a third-party notices file for every exported game, from [`LICENSE`](../LICENSE) and [`third_party/licenses/`](../third_party/licenses/).

**Maxmod** ([audio.md](audio.md)): a ROM that contains it, one whose game calls `audio_bank_set()`, `music_*()` or `sfx_*()`, must also include Maxmod's notice, [`third_party/licenses/maxmod.txt`](../third_party/licenses/maxmod.txt) (the vendored tag's `COPYING`, also in `third_party/maxmod/`). Other ROMs don't contain it (it is linked only through those calls) and owe nothing for it. ISC asks for the copyright and permission notice only: no copyleft, no source to offer. The same holds for web pages: a page whose game registers a bank links Maxmod's player and the engine's C port of Maxmod's GBA mixer (`src/web/mixer.c`, which follows `mixer_asm.s`'s algorithm; [audio.md](audio.md#web)), and includes the same notice; other pages contain none of it. `mmutil`, which builds the sound bank, runs on the developer's PC and is not linked into games ([below](#host-tools)). Maxmod calls no C library function the engine doesn't provide: the engine never calls `mmInitDefault()` or `mmEnd()`, the two that allocate and free, and `--gc-sections` drops them, so `libc.a` stays out of the link (every such ROM's `*_rom_checks` checks it).

**SCOWL** (Kevin Atkinson's word lists, version 2020.12.07): the `servle` example's word lists (`examples/servle/words/`, packed into its script) are derived from it: a modified, hand-curated selection of SCOWL's words, marked as such where they are described (Ispell's notice, which SCOWL carries through VarCon, asks it of modified versions). Its notice, [`third_party/licenses/scowl.txt`](../third_party/licenses/scowl.txt), with WordNet's and Ispell's notices, which SCOWL includes, asks for the copyright and permission notices in copies, and covers those lists only: they are the example's data, not part of the engine, so no other game owes it unless it reuses them.

### Rules that keep it this way

- **Never include `tonc_libgba.h`.** It is removed from the vendored copy ([VENDORED.md](../third_party/libtonc/VENDORED.md)). libtonc's libgba compatibility header carries libgba's LGPL v2+ notice and is standalone (nothing else in libtonc includes it). LGPL code statically linked into a ROM would oblige games to allow relinking.
- **Write our own crt0 and linker script.** devkitARM's GBA startup code (`gba_crt0.s`) is MPL 2.0, which would require every game to tell recipients where to get that file's source. Its linker script (`gba_cart.ld`, by Jeff Frohwein) carries no license, only a note releasing it into the public domain. The engine also needs its own ROM header anyway (the one field that is Nintendo's, the BIOS logo, is written by `tools/gbafix.py`; see [Nintendo material](#nintendo-material)).
- **Keep newlib out of the link.** GCC can emit `memcpy`/`memset` calls even in code that never calls libc. The engine provides its own `memcpy`, `memset`, `memmove`, `memcmp` and `strlen` (`src/gba/libc.c`, backed by libtonc's `tonccpy`/`toncset` and linked into every ROM as an object), so newlib and its many notices are not linked. Check the link map when adding code; every ROM's `*_rom_checks` test fails if `libc.a` appears in it ([development.md](development.md#tests)).

### Provenance note for legal review

Two libtonc headers say parts came from libgba: `tonc_bios.h` ("pretty much copied verbatim from Pern and dkARM's libgba", itself from the CowBite spec and GBATEK) and `tonc_memdef.h` ("comms items taken from libgba"). Both contain hardware facts (register addresses, bit definitions, BIOS call numbers and prototypes), which are generally not copyrightable, and libtonc as a whole is MIT. Worth confirming in the planned legal review.

## Host tools

These run on the developer's PC and are not linked into games. Their obligations fall on whoever redistributes them (e.g. the editor package), not on games.

| Tool | License | Notes |
| --- | --- | --- |
| `mmutil` (soundbank builder; BlocksDS's, [blocksds/mmutil](https://github.com/blocksds/mmutil), tag `v1.24.0-blocks`) | ISC (`COPYING`: © 2008 Mukunda Johnson; every source file carries `SPDX-License-Identifier: ISC`, and `source/nds.c` adds © 2026 Antonio Niño Díaz) | Redistribution (e.g. in the editor package) must include the copyright and permission notice (`COPYING`, which `tools/build-mmutil.sh` installs beside the binary). Builds the sound banks of the engine's tests and examples (`serval_add_soundbank()`), and of games built by hand |
| GCC toolchain (devkitARM or ARM `arm-none-eabi-gcc`) | GPL v3 | Compiled games are not GPL. Check devkitARM's redistribution terms before bundling |
| mGBA fork (emulator / debugger) | MPL 2.0 | File-level copyleft: publish changes to mGBA files |

## Nintendo material

The BIOS is not shipped: no Nintendo BIOS code is in the engine; emulators use their own (mGBA's built-in replacement, for instance).

A ROM header does carry one Nintendo-owned item: the 156-byte logo bitmap at 0x04-0x9F, which `tools/gbafix.py` writes into every ROM. The GBA BIOS compares those bytes with its own copy and refuses to boot a cartridge whose header differs, so the bitmap is what makes a ROM run on hardware at all; emulators do not check it. It is used for that interoperability only — the same use devkitARM's `gbafix` has made since 2004 — and it stays Nintendo's: it is not covered by the engine's MIT license, and games built with the engine ship it only because the BIOS requires it.

Nothing else Nintendo-owned is in a ROM: no BIOS, no logo variants, no font or art from any Nintendo title.
