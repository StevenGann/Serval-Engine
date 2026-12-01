#ifndef SERVAL_CORE_VM_INTERNAL_H
#define SERVAL_CORE_VM_INTERNAL_H

// Engine-internal: the VM's engine calls that only the GBA build has (sound,
// music, text, buttons, brightness, palette writes; the web build compiles
// the GBA files).
// vm.c makes the portable SYS calls itself (VM_SYS_CAMERA_SET,
// VM_SYS_RANDOM_RANGE, VM_SYS_PATH_START, VM_SYS_PATH_STOP and the map's,
// VM_SYS_MAP_CELL to VM_SYS_MAP_TAGS_IN) and hands every
// other one to serval_vm_platform_call, implemented in src/gba/vm_platform.c
// (GBA and web) and in src/host/platform.c (host: records the call for the
// tests).

#include "serval/vm.h"

// fn: a VM_SYS_* number other than those above. args: the call's
// arguments in the order they were pushed (args[0] first), as many as the
// SYS table in docs/vm.md gives it (the sound calls': already in their C
// parameters' ranges, vm.c's sound_call). ptr: what vm.c resolved from an index
// argument (VM_SYS_TEXT_PRINT, VM_SYS_TEXT_PRINT_CENTERED: the string;
// VM_SYS_PSG_MUSIC_PLAY: the PsgSong;
// VM_SYS_SPRITE_SET_COLORS and VM_SYS_TILESET_SET_COLORS: the colors read
// from the array, as many as the count says, valid until the next SYS call),
// otherwise NULL; vm.c has already warned about and skipped calls whose
// index (or array and count) was bad. Returns the call's result (button calls: 0 or 1), 0 for
// calls without one.
s32 serval_vm_platform_call(u32 fn, const s32* args, const void* ptr);

// The save calls, once vm_use_saves() has set this (NULL before: the VM warns
// and makes none). A pointer so that vm.c doesn't link save.c. Only vm_save.c
// sets it, and tests that take saves away again.
typedef s32 ServalVmSaveCall(u32 fn, u32 slot, void* data, u32 size, u16 version);
extern ServalVmSaveCall* serval_vm_save;
ServalVmSaveCall serval_vm_save_call; // calls it (vm.c): Asyncify knows it by name

// For tools that inspect a running VM from C (the host's script runner,
// tests/svlua/runner.c; the engine never calls them): the object entity e is
// attached to, or -1 if it is not attached; its instance field n (0 if it is
// not attached or n >= VM_FIELDS); cell n of the RAM arrays' pool (0 if n >=
// VM_ARRAY_CELLS). Read only: no warnings, no stale-binding cleanup.
int serval_vm_attached_object(Entity e);
s32 serval_vm_field(Entity e, u32 n);
s32 serval_vm_array_cell(u32 n);

// vm fixed cost: for the tests, true if the scheduler's own bookkeeping (the
// bitmaps of contexts in use and of bound slots, and which bindings' objects
// have Step and Animation End handlers, vm.c) matches the contexts and
// bindings it summarizes. The scheduler's passes visit only what it lists.
bool serval_vm_bookkeeping_ok(void);

// Host build only (src/host/platform.c): what serval_vm_platform_call saw,
// for the tests. Not defined in GBA or web builds.
typedef struct {
    u32 calls;            // platform calls since the test last zeroed this
    u32 fn;               // the latest call's VM_SYS_* number
    s32 args[5];          // its arguments (unused ones 0)
    const void* ptr;      // its resolved string, song or colors
    s32 button_value;     // what VM_SYS_BUTTON_DOWN and VM_SYS_BUTTON_PRESSED return
    s32 sound_value;      // sound: what the sound calls with a result return (music_playing,
                          // music_paused, sfx_playing: 0 or 1; sfx_play, sfx_play_ex: a handle)
    void (*during)(void); // if set, called by each call: stands in for game code
                          // that runs during vm_step or vm_events
} ServalHostVmCalls;
extern ServalHostVmCalls serval_host_vm_calls;

// The fast ops (vm.c, fast_ops(); docs/vm.md "Where the interpreter runs"):
// the common ops a second time, which on the GBA is ARM code in IWRAM. A ROM
// has them only if it asks, since they take IWRAM: serval_add_rom()'s
// VM_IWRAM links src/gba/vm_iwram.c, which defines serval_vm_execute as the
// interpreter that uses them, and the VM runs handlers with that one. A ROM
// without it has no serval_vm_execute (the VM's reference is weak) and links
// neither that interpreter nor the fast ops: its own is the one it always
// had. Host and web builds have one interpreter, with the fast ops.
#ifdef SERVAL_GBA
struct ServalVmContext;
typedef u32 ServalVmExecute(struct ServalVmContext* c, bool reaction);
ServalVmExecute serval_vm_execute_fast;
extern ServalVmExecute* const serval_vm_execute __attribute__((weak));
#endif
// Tests: while set, every op runs in the interpreter's own loop and none in
// the fast ops, so that a test can run a script both ways and compare.
extern bool serval_vm_plain_ops;

#endif // SERVAL_CORE_VM_INTERNAL_H
