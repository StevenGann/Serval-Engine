// The bytecode VM (vm.h; the format and every rule are in docs/vm.md): the
// blob loader, the interpreter, the scheduler (contexts, waits, behaviours and
// reactions, the event queue) and the bridge to entities and engine calls.
// Portable: the engine calls only the GBA build has (sound, music, text,
// buttons, brightness, blending, palette writes) go through
// serval_vm_platform_call (vm_internal.h).
//
// vm_step() runs, in this order: the resume pass, Animation End (queued for
// animations finished since the last check), a drain of the event queue, the
// Step reactions, and a second drain. A binding's Create-pending flag keeps an
// entity's Step reaction from running before its Create was drained.
// vm_events() drains the queue, then runs the collision pass over
// vm_collide's pairs, draining after each overlap it finds.
//
// Behaviours (Create, Room Start, vm_start threads) may wait; reactions (every
// other event) run to completion. A reaction for an entity whose behaviour
// waits runs on top of it, in the same context: the behaviour's registers are
// saved in `below`, the reaction's activation starts at the behaviour's stack
// top, and when the reaction ends (or faults) the registers come back. One
// save slot is enough: reactions never wait, and events are only dispatched
// while no script runs (vm_step and vm_events refuse to nest).
//
// The blob is read in place, byte by byte (little-endian, no alignment), and
// every read is checked against its size first: a bad jump or a handler that
// runs off the end warns and halts that script, never reads past the blob.

#include "serval/vm.h"

#include "../ecs/ecs_internal.h"
#include "serval/debug.h"
#include "serval/map.h"
#include "serval/math.h"
#include "serval/physics.h"
#include "serval/random.h"
#include "serval/save.h"
#include "serval/text.h"
#include "sprite_internal.h"
#include "vm_internal.h"
#include "warn.h"

// --- State -------------------------------------------------------------------

enum {
    CTX_FREE,        // not in use
    CTX_READY,       // started by vm_start(): runs in the next resume pass
    CTX_RUNNING,     // executing
    CTX_WAIT_FRAMES, // WAIT: resumes when wait_frames counts down to 0
    CTX_WAIT_ANIM,   // WAIT_ANIM: resumes once anim_finished(self)
    CTX_WAIT_MOVE,   // WAIT_MOVE: resumes once self has no C_PATH
};

// What a reaction on top of a waiting behaviour saves and restores.
typedef struct {
    u32 pc;          // blob offset of the next opcode
    Entity other;    // the running handler's other entity, else ENTITY_NONE
    u16 wait_frames; // CTX_WAIT_FRAMES: resume passes left
    u8 state;        // CTX_*
    u8 event;        // the VM_EV_* handler it runs
    u8 sp, fp, cp;   // stack top, frame start, call depth
    u8 base;         // the activation's floor: 0, or the sp of the behaviour beneath
} Registers;

typedef struct ServalVmContext {
    Registers r;
    Registers below;       // the waiting behaviour's, while `stacked`
    Entity self;           // bound entity, or ENTITY_NONE for a thread (vm_start)
    bool stacked;          // a reaction runs on top of the behaviour in `below`
    s32 stack[VM_STACK];   // operands, and the locals of every frame
    u32 call_pc[VM_CALLS]; // CALL's return points
    u8 call_fp[VM_CALLS];  // and the callers' frames
} Context;

typedef struct {
    Entity e, other;
    u8 event;
} QueuedEvent;

SERVAL_EWRAM_BSS static Context contexts[VM_CONTEXTS];
SERVAL_EWRAM_BSS static s32 globals[VM_GLOBALS];
SERVAL_EWRAM_BSS static s32 array_cells[VM_ARRAY_CELLS]; // the RAM arrays' pool
// The colors a SYS sprite_set_colors or tileset_set_colors reads from its
// array: at most a whole palette RAM's (16 banks of 16).
#define SYS_MAX_COLORS 256
SERVAL_EWRAM_BSS static Color sys_colors[SYS_MAX_COLORS];
SERVAL_EWRAM_BSS static QueuedEvent queue[VM_EVENT_QUEUE];
// How many Create events in the queue are for an entity in each slot (any
// generation): create_queued() looks through the queue only for a slot that
// has one, so attaching a room's worth of entities at once stays linear.
SERVAL_EWRAM_BSS static u16 creates_queued[MAX_ENT];
_Static_assert(VM_EVENT_QUEUE >= 2 * MAX_ENT, "a room's Creates and Room Starts fit the queue");
_Static_assert((VM_EVENT_QUEUE & (VM_EVENT_QUEUE - 1)) == 0, "the queue's ring wraps with a mask");
// Bindings, by entity slot: the attached entity's handle (ENTITY_NONE: none),
// its object, its live context + 1 (0: none), its BIND_* flags and its
// instance fields.
SERVAL_EWRAM_BSS static Entity bound[MAX_ENT];
SERVAL_EWRAM_BSS static u16 bound_object[MAX_ENT];
SERVAL_EWRAM_BSS static u8 bound_context[MAX_ENT];
SERVAL_EWRAM_BSS static u8 bound_flags[MAX_ENT];
SERVAL_EWRAM_BSS static s32 fields[MAX_ENT][VM_FIELDS];

enum {
    BIND_CREATE_PENDING = 1, // its Create is queued: no Step reaction yet
    BIND_ANIM_DONE = 2,      // anim_finished() at the latest Animation End check
    BIND_STEP = 4,           // its object has a Step handler (note_binding)
};

// What the scheduler's passes visit, kept as it changes so that a pass costs
// what is live, not every slot (bit n of word n / 32): the contexts in use
// (state not CTX_FREE: start_context sets the bit, halt and install clear
// it), the bound entity slots (bound[slot] not ENTITY_NONE: note_binding,
// unbind and install) and those of them whose object has an Animation End
// handler. With nothing running and nothing attached, vm_step() reads a few
// words instead of 32 contexts and twice 128 slots.
#define BIT_WORDS(n) (((n) + 31) / 32)
SERVAL_EWRAM_BSS static u32 live_contexts[BIT_WORDS(VM_CONTEXTS)];
SERVAL_EWRAM_BSS static u32 bound_slots[BIT_WORDS(MAX_ENT)];
SERVAL_EWRAM_BSS static u32 anim_end_slots[BIT_WORDS(MAX_ENT)];

// Bytes per element of each kind of array (docs/vm.md "Array table"); RAM
// arrays are cells of the pool.
static const u8 element_size[VM_ARRAY_KIND_COUNT] = {
    [VM_ARRAY_RAM] = 0, [VM_ARRAY_S8] = 1,  [VM_ARRAY_U8] = 1,
    [VM_ARRAY_S16] = 2, [VM_ARRAY_U16] = 2, [VM_ARRAY_S32] = 4};

static const u8* blob; // the loaded blob; NULL: none
static u32 blob_size;
static u32 object_count, string_count, global_count, array_count;
static u32 array_table; // blob offset of the array table
static u32 ram_layout;  // fingerprint of the RAM arrays' layout, for vm_reload
static VmBindings bindings;
static u32 queue_head, queue_count;
static u32 ops_frame;             // vm_ops_this_frame()
ServalVmSaveCall* serval_vm_save; // vm_use_saves()
static bool in_phase;             // inside vm_step(), vm_events() or vm_kill()'s Destroy logic

#define BEHAVIOUR_EVENTS (1u << VM_EV_CREATE | 1u << VM_EV_ROOM_START)

_Static_assert(VM_CONTEXTS < 255, "bound_context holds a context index + 1 in a u8");
_Static_assert(MAX_ENT <= 256, "an entity slot fits a handle's low byte");
_Static_assert(VM_GLOBALS >= 256, "LDG and STG take any u8 global index");
_Static_assert(VM_STACK <= 255, "sp, fp and base are u8");
_Static_assert(VM_CALLS <= 255, "cp is a u8");

// --- Warnings ----------------------------------------------------------------

#ifdef SERVAL_DEBUG
// Each kind of problem is reported once per loaded blob (vm_load, vm_reload
// and vm_unload start over), not every frame a faulty script runs (docs/vm.md).
enum {
    WARN_ESCAPED,
    WARN_UNKNOWN_OP,
    WARN_OVERFLOW,
    WARN_UNDERFLOW,
    WARN_CALL_DEPTH,
    WARN_DIV_ZERO,
    WARN_BUDGET,
    WARN_REACTION_BUDGET,
    WARN_LOCAL,
    WARN_ARRAY,
    WARN_ARRAY_INDEX,
    WARN_ARRAY_ROM,
    WARN_SELF,
    WARN_WAIT_ANIM,
    WARN_REACTION_WAIT,
    WARN_PROPERTY,
    WARN_PROP_ENTITY,
    WARN_PROP_COMPONENT,
    WARN_PROP_READ_ONLY,
    WARN_FIELD_UNATTACHED,
    WARN_SPAWN_OBJECT,
    WARN_SPAWN_FULL,
    WARN_NEXTI_OBJECT,
    WARN_KILL_NONE,
    WARN_SYS,
    WARN_SONG,
    WARN_PATH,
    WARN_COLORS_ARRAY,
    WARN_COLORS_COUNT,
    WARN_SAVE_UNUSED, // saves: no vm_use_saves(), not a RAM array, a version past a u16
    WARN_SAVE_ARRAY,
    WARN_SAVE_VERSION,
    WARN_TEXT_FORMAT,
    WARN_SOUND_VOLUME, // sound: a volume, pan or priority outside its range
    WARN_SOUND_PAN,
    WARN_SOUND_PRIORITY,
    WARN_STRING,
    WARN_NO_CONTEXT,
    WARN_QUEUE_FULL,
    WARN_STALE,
    WARN_ATTACH_BLOB,
    WARN_ATTACH_OBJECT,
    WARN_ATTACH_ENTITY,
    WARN_START_BLOB,
    WARN_START_OBJECT,
    WARN_START_HANDLER,
    WARN_EVENT,
    WARN_EVENT_DESTROY_NONE,
    WARN_LOAD_IN_PHASE,
    WARN_NESTED_PHASE,
    WARN_GLOBAL,
    WARN_VM_KILL_NONE,
    WARN_COLLIDE_MASK,
    WARN_COLLIDE_FULL,
    WARN_COUNT
};
static bool warned[WARN_COUNT];

static bool first_warning(u32 problem) {
    if (warned[problem])
        return false;
    warned[problem] = true;
    return true;
}
#define WARN_ONCE(problem, ...)                                                                    \
    do {                                                                                           \
        if (first_warning(problem))                                                                \
            SERVAL_WARN(__VA_ARGS__);                                                              \
    } while (0)

static void reset_warnings(void) {
    for (u32 k = 0; k < WARN_COUNT; k++)
        warned[k] = false;
}

static const char* const event_names[VM_EV_COUNT] = {"Create",    "Step",          "Destroy",
                                                     "Collision", "Animation End", "Room Start"};
#else
#define WARN_ONCE(problem, ...) ((void)0)
static void reset_warnings(void) {}
#endif

// --- Debug link hooks --------------------------------------------------------

// debug link: where the debug link's agent (its VM part, src/core/vm_link.c;
// docs/debug-link.md) reaches into the VM, in debug builds with the agent
// (SERVAL_LINK_AGENT): a BRK and the faults in execute(), a context halting or
// a reaction ending (a step's end), the phases (STATS' vm_cycles), the queue
// (its peak) and loading (LOADED). In every other build each hook is nothing,
// so release builds compile exactly as before. The functions are in the debug
// link block at the end of this file.
#ifdef SERVAL_LINK_AGENT
#include "link_internal.h"
static u32 link_brk(Context* c, u32 at, u32 sp, u32 fp);
static void link_fault(Context* c, u32 kind, u32 problem, u32 at, u32 sp, u32 fp);
static void link_halted(Context* c, bool reaction);
static void link_settle(void);
static void link_queued(u32 count);
static void link_loaded(void);
// The stepped context ended where the game can't park yet: inside another
// script's run, or a reaction's end before react() has given the behaviour
// beneath its return points back. It parks at the next settle point: the end
// of a behaviour's run (run()), or of react().
SERVAL_EWRAM_BSS static bool link_ended;
#define LINK_FAULT(kind, problem) link_fault(c, LINK_FAULT_##kind, problem, at, sp, fp)
#define LINK_HALTED(c, reaction)                                                                   \
    do {                                                                                           \
        if (serval_vm_link_stepping == context_index(c) + 1)                                       \
            link_halted(c, reaction);                                                              \
    } while (0)
#define LINK_SETTLE() (link_ended ? link_settle() : (void)0)
#define LINK_RAN(reaction) ((reaction) ? (void)0 : LINK_SETTLE())
#define LINK_QUEUED(count) link_queued(count)
#define LINK_PHASE(begin) (serval_vm_link_attached ? serval_vm_link_phase(begin) : (void)0)
#define LINK_LOADED() link_loaded()
// debug link (E9): a thread's object, which a hot reload restarts it from.
static void link_thread(const Context* c, u32 object);
#define LINK_THREAD(c, object) link_thread(c, object)
#else
#define LINK_FAULT(kind, problem) ((void)0)
#define LINK_HALTED(c, reaction) ((void)0)
#define LINK_RAN(reaction) ((void)0)
#define LINK_SETTLE() ((void)0)
#define LINK_QUEUED(count) ((void)0)
#define LINK_PHASE(begin) ((void)0)
#define LINK_LOADED() ((void)0)
#define LINK_THREAD(c, object) ((void)0)
#endif

// --- Blob access -------------------------------------------------------------

static u32 le16(const u8* p) {
    return (u32)p[0] | (u32)p[1] << 8;
}

static u32 le32(const u8* p) {
    return le16(p) | le16(p + 2) << 16;
}

static const u8* object_record(u32 object) {
    return blob + VM_HEADER_SIZE + object * VM_OBJECT_SIZE;
}

// The handler's blob offset, 0 if the object has none.
static u32 handler_of(u32 object, u32 event) {
    return le32(object_record(object) + 8 + event * 4);
}

// String `index` (< string_count). vm_load checked that its NUL is inside the
// blob.
static const char* string_of(u32 index) {
    return (const char*)(blob +
                         le32(blob + VM_HEADER_SIZE + object_count * VM_OBJECT_SIZE + index * 4));
}

// String `index` of the blob, or NULL (warning) if there is no such string.
static const char* string_at(s32 index) {
    if (index < 0 || (u32)index >= string_count) {
        WARN_ONCE(WARN_STRING, "vm: string index %d is not in the blob (%u strings)", (int)index,
                  string_count);
        return NULL;
    }
    return string_of((u32)index);
}

// A cell holding an entity handle. Values that no u16 handle has are no
// entity, rather than another entity's handle once truncated.
static Entity cell_entity(s32 value) {
    return value >= 0 && value <= 0xFFFF ? (Entity)value : ENTITY_NONE;
}

// --- Contexts and bindings ---------------------------------------------------

static void set_bit(u32* bits, u32 n) {
    bits[n / 32] |= 1u << (n % 32);
}

static void clear_bit(u32* bits, u32 n) {
    bits[n / 32] &= ~(1u << (n % 32));
}

// The index of m's lowest set bit; m is not 0. By a de Bruijn sequence: the
// ARM7TDMI has no instruction that counts zeros.
static u32 lowest_bit(u32 m) {
    static const u8 position[32] = {0,  1,  28, 2,  29, 14, 24, 3, 30, 22, 20, 15, 25, 17, 4,  8,
                                    31, 27, 13, 23, 21, 19, 16, 7, 26, 12, 18, 6,  11, 5,  10, 9};
    return position[((m & (0u - m)) * 0x077CB531u) >> 27];
}

// The first bit set in `bits` (`count` of them) at or after `from`, or `count`
// if there is none. A pass asks again at each step, so it sees what the steps
// before changed, as a scan of every slot would.
static u32 next_bit(const u32* bits, u32 count, u32 from) {
    if (from >= count)
        return count;
    u32 w = from / 32;
    u32 m = bits[w] & ~0u << (from % 32);
    while (!m) {
        if (++w == BIT_WORDS(count))
            return count;
        m = bits[w];
    }
    return w * 32 + lowest_bit(m);
}

static u32 context_index(const Context* c) {
    return (u32)(c - contexts);
}

// Sets the registers a handler starts with: at pc, with `other` as OTHER, an
// empty frame at `top` (0, or the stack top of the behaviour beneath), no
// wait. Field by field: assigning a whole Registers costs a memset of it
// first (its padding), a call, at every reaction.
static void start_registers(Registers* r, u32 pc, Entity other, u32 state, u32 event, u32 top) {
    r->pc = pc;
    r->other = other;
    r->wait_frames = 0;
    r->state = (u8)state;
    r->event = (u8)event;
    r->sp = r->fp = r->base = (u8)top;
    r->cp = 0;
}

// Frees the context, a behaviour beneath a reaction included, and clears its
// entity's link to it.
static void halt(Context* c) {
    if (c->self != ENTITY_NONE) {
        u32 slot = entity_index(c->self);
        if (slot < MAX_ENT && bound_context[slot] == context_index(c) + 1)
            bound_context[slot] = 0;
    }
    c->r.state = CTX_FREE;
    c->stacked = false;
    clear_bit(live_contexts, context_index(c));
    LINK_HALTED(c, false); // debug link: a stepped context ended
}

// The running handler has ended (or faulted): a reaction on top of a
// behaviour gives the context back to it, exactly as it was; anything else
// frees the context.
static void finish(Context* c) {
    if (c->stacked) {
        c->r = c->below;
        c->stacked = false;
        LINK_HALTED(c, true); // debug link: a stepped reaction ended
    } else {
        halt(c);
    }
}

static void clear_fields(u32 slot) {
    for (u32 k = 0; k < VM_FIELDS; k++)
        fields[slot][k] = 0;
}

// Detaches slot's entity, halting its live context and clearing its instance
// fields.
static void unbind(u32 slot) {
    u32 live = bound_context[slot];
    bound_context[slot] = 0;
    bound[slot] = ENTITY_NONE;
    clear_bit(bound_slots, slot);
    clear_bit(anim_end_slots, slot);
    clear_fields(slot);
    if (live)
        halt(&contexts[live - 1]);
}

// True if an entity is attached in slot. A binding whose entity was destroyed
// behind the VM's back (entity_destroy instead of vm_kill) is stale: it is
// cleared and its context halted.
static bool attached(u32 slot) {
    Entity e = bound[slot];
    if (e == ENTITY_NONE)
        return false;
    if (serval_entity_alive(e))
        return true;
    WARN_ONCE(WARN_STALE,
              "vm: entity %u (object %u) was destroyed while attached; its script is halted. "
              "Destroy scripted entities with vm_kill, or vm_detach them first",
              slot, (u32)bound_object[slot]);
    unbind(slot);
    return false;
}

// Takes the first free context (pool index order), or warns and returns NULL.
static Context* start_context(u32 pc, Entity self, Entity other, u32 event, u32 state) {
    for (u32 w = 0; w < BIT_WORDS(VM_CONTEXTS); w++) {
        u32 free = ~live_contexts[w];
        if (!free)
            continue;
        u32 k = w * 32 + lowest_bit(free);
        if (k >= VM_CONTEXTS)
            break;
        Context* c = &contexts[k];
        start_registers(&c->r, pc, other, state, event, 0);
        c->self = self;
        c->stacked = false;
        set_bit(live_contexts, k);
        if (self != ENTITY_NONE)
            bound_context[entity_index(self)] = (u8)(k + 1);
        return c;
    }
#ifdef SERVAL_DEBUG
    WARN_ONCE(WARN_NO_CONTEXT,
              "vm: all %d contexts are busy; a %s handler is dropped (too many scripts waiting "
              "at once?)",
              VM_CONTEXTS, event < VM_EV_COUNT ? event_names[event] : "?");
#endif
    return NULL;
}

// Queues an event; false (warning) if the queue is full and it is dropped.
static bool enqueue(Entity e, Entity other, u32 event) {
    if (queue_count == VM_EVENT_QUEUE) {
#ifdef SERVAL_DEBUG
        WARN_ONCE(WARN_QUEUE_FULL,
                  "vm: the event queue is full (%d events); a %s event for entity %u is dropped",
                  VM_EVENT_QUEUE, event_names[event], (u32)entity_index(e));
#endif
        return false;
    }
    QueuedEvent* q = &queue[(queue_head + queue_count) % VM_EVENT_QUEUE];
    q->e = e;
    q->other = other;
    q->event = (u8)event;
    queue_count++;
    LINK_QUEUED(queue_count); // debug link: STATS' queue peak
    if (event == VM_EV_CREATE && entity_index(e) < MAX_ENT)
        creates_queued[entity_index(e)]++;
    return true;
}

// True if a Create event for e is in the queue. Only a slot with a Create
// queued needs the look through the queue.
static bool create_queued(Entity e) {
    if (entity_index(e) >= MAX_ENT || !creates_queued[entity_index(e)])
        return false;
    for (u32 k = 0; k < queue_count; k++) {
        const QueuedEvent* q = &queue[(queue_head + k) % VM_EVENT_QUEUE];
        if (q->e == e && q->event == VM_EV_CREATE)
            return true;
    }
    return false;
}

// True if the object record has a handler for the event (a nonzero offset).
static bool has_handler(const u8* record, u32 event) {
    const u8* offset = record + 8 + event * 4;
    return (offset[0] | offset[1] | offset[2] | offset[3]) != 0;
}

// Tells the scheduler's passes about slot's binding, just made: bound[slot]
// and bound_object[slot] are set, BIND_STEP is clear and so are the slot's
// bits (unbind and install clear them). The slot is bound, and its object
// may have Step and Animation End handlers.
static void note_binding(u32 slot) {
    const u8* record = object_record(bound_object[slot]);
    set_bit(bound_slots, slot);
    if (has_handler(record, VM_EV_STEP))
        bound_flags[slot] |= BIND_STEP;
    if (has_handler(record, VM_EV_ANIM_END))
        set_bit(anim_end_slots, slot);
}

// Attaches a live entity to a valid object and queues its Create, unless one
// is queued already (attaching twice before a drain queues one Create). Its
// Step reaction waits until that Create is drained; a Create the full queue
// drops is never drained, so it doesn't hold Step back. Its instance fields
// start at zero: an unattached slot's always are (unbind and install clear
// them).
static void bind(Entity e, u32 object) {
    u32 slot = entity_index(e);
    if (attached(slot))
        unbind(slot); // rebinding: its live context is halted first
    bound[slot] = e;
    bound_object[slot] = (u16)object;
    bound_context[slot] = 0;
    bool pending = create_queued(e) || enqueue(e, ENTITY_NONE, VM_EV_CREATE);
    bound_flags[slot] = pending ? BIND_CREATE_PENDING : 0;
    note_binding(slot);
}

// --- Entities ----------------------------------------------------------------

// The component each engine property belongs to (0: none, VM_P_TAGS).
static const u32 prop_component[VM_P_COUNT] = {
    C_POS,  C_POS, C_VEL,  C_VEL,  C_SPR,  C_SPR,  C_SPR,  C_SPR,  C_SPR,  C_SPR, C_BODY,
    C_BODY, 0,     C_ANIM, C_ANIM, C_BODY, C_BODY, C_BODY, C_BODY, C_BODY, 0};
// A property appended to vm.h without a row here would silently get component 0
// (no warning when it's missing) and fall into set_prop's default case.
_Static_assert(VM_P_COUNT == 21, "add the new property to prop_component, get_prop and set_prop "
                                 "(and READ_ONLY_PROPS if scripts can't write it)");
_Static_assert(VM_P_FIELD0 >= VM_P_COUNT && VM_P_FIELD0 + VM_FIELDS <= 256,
               "the instance fields follow the engine properties, within a u8 operand");

// The properties SETP refuses (warning): the engine sets them.
#define READ_ONLY_PROPS (1u << VM_P_BODY_CONTACT | 1u << VM_P_OBJECT)
_Static_assert(VM_P_COUNT <= 32, "READ_ONLY_PROPS has a bit per engine property");

static bool read_only(u32 prop) {
    return prop < VM_P_COUNT && (READ_ONLY_PROPS >> prop & 1u);
}

// VM_P_TAGS: C_GAME(0) to C_GAME(14) of ent_mask, as bits 0 to 14.
#define TAG_SHIFT 16
#define TAG_BITS 0x7FFFu
_Static_assert(C_GAME(0) == 1u << TAG_SHIFT && C_GAME(14) == 1u << (TAG_SHIFT + 14),
               "VM_P_TAGS maps C_GAME(n) to bit n");

// Who reads or writes a property, for its warnings: the GETP/SETP ops at a
// pc, or one of the host calls (vm_prop, vm_set_prop) by name.
typedef struct {
    const char* call; // NULL for the ops
    u32 at;           // the ops' pc
} PropUser;

// WARN_ONCE with the user in front: "vm: GETP/SETP at 0x..: " or "vm_prop: ".
#define PROP_WARN(user, problem, fmt, ...)                                                         \
    do {                                                                                           \
        if ((user).call)                                                                           \
            WARN_ONCE(problem, "%s: " fmt, (user).call, __VA_ARGS__);                              \
        else                                                                                       \
            WARN_ONCE(problem, "vm: GETP/SETP at 0x%x: " fmt, (user).at, __VA_ARGS__);             \
    } while (0)

// The slot of entity e for a read or write of `prop`, or -1 (warning) for an
// unknown property, a dead entity, or a field of an unattached one. `cell` is
// what named the entity, for the warning (the op's cell, or e itself).
static int prop_slot(u32 prop, Entity e, s32 cell, PropUser user) {
    (void)cell; // only for warnings
    bool field = prop >= VM_P_FIELD0 && prop < VM_P_FIELD0 + VM_FIELDS;
    if (prop >= VM_P_COUNT && !field) {
        PROP_WARN(user, WARN_PROPERTY,
                  "no property %u (the engine's are 0 to %d, the instance fields %d to %d); "
                  "reads 0, writes nothing",
                  prop, VM_P_COUNT - 1, VM_P_FIELD0, VM_P_FIELD0 + VM_FIELDS - 1);
        return -1;
    }
    if (!serval_entity_alive(e)) {
        PROP_WARN(user, WARN_PROP_ENTITY,
                  "entity %d is not alive (stale handle?); reads 0, writes nothing", (int)cell);
        return -1;
    }
    u32 i = entity_index(e);
    if (field) {
        // e is alive in slot i, so a binding there that is still attached is
        // e's.
        if (!attached(i)) {
            PROP_WARN(user, WARN_FIELD_UNATTACHED,
                      "entity %u is not attached to an object, so it has no instance fields "
                      "(property %u); reads 0, writes nothing",
                      i, prop);
            return -1;
        }
        return (int)i;
    }
    if (!ent_has(i, prop_component[prop]))
        PROP_WARN(user, WARN_PROP_COMPONENT,
                  "entity %u lacks the component of property %u (C_POS for X/Y, C_VEL for "
                  "VX/VY, C_BODY for BODY_*, C_ANIM for ANIM_TIME/STEP, else C_SPR); its array "
                  "is used anyway",
                  i, prop);
    return (int)i;
}

// The entity that the last GETP or SETP found alive, while it can be relied
// on: a handler reads and writes several properties of one entity (self,
// mostly), and finding the same handle alive each time was most of what an
// access cost (a third of scriptmark's VM time). Nothing destroys an entity
// or detaches one while execute() runs its ops, except what an engine call
// or a debugger may do: execute() forgets the entity when it starts and after
// SYS, SPAWN, KILL and BRK. `cell` is -1 for none, which no entity's cell is.
static struct {
    s32 cell;
    u8 slot;
    bool fields; // also found attached: its instance fields can be used
} checked = {-1, 0, false};

static inline void forget_checked(void) {
    checked.cell = -1;
}

// The slot for GETP or SETP of `prop` on the entity in `cell`, as prop_slot.
static int op_prop_slot(u32 prop, s32 cell, u32 at) {
    const bool field = prop >= VM_P_FIELD0 && prop < VM_P_FIELD0 + VM_FIELDS;
    if (cell == checked.cell && cell >= 0) {
        u32 i = checked.slot;
#ifdef SERVAL_DEBUG // the component's warning is per property
        if (prop < VM_P_COUNT && ent_has(i, prop_component[prop]))
            return (int)i;
#else
        if (prop < VM_P_COUNT)
            return (int)i;
#endif
        if (field && checked.fields)
            return (int)i;
    }
    int i = prop_slot(prop, cell_entity(cell), cell, (PropUser){NULL, at});
    if (i >= 0) {
        if (cell != checked.cell) {
            checked.cell = cell;
            checked.slot = (u8)i;
            checked.fields = field;
        } else if (field) {
            checked.fields = true;
        }
    }
    return i;
}

// True (warning) if `prop` is one the engine owns, which a write must refuse
// whatever the entity.
static bool read_only_refused(u32 prop, PropUser user) {
    if (!read_only(prop))
        return false;
    PROP_WARN(user, WARN_PROP_READ_ONLY,
              "property %u is read-only (VM_P_BODY_CONTACT, VM_P_OBJECT: the engine sets "
              "them); nothing is written",
              prop);
    return true;
}

// Where each engine property lives and how wide it is: the pool's array and
// its element type, taken from the array itself. PROP_SPECIAL: not an array
// element (get_prop and set_prop say what it is).
enum { PROP_S32, PROP_U16, PROP_S16, PROP_U8, PROP_S8, PROP_SPECIAL };
typedef struct {
    void* pool;
    u8 kind;
} PropPool;
#define POOL(array)                                                                                \
    {array,                                                                                        \
     _Generic((array)[0], s32: PROP_S32, u16: PROP_U16, s16: PROP_S16, u8: PROP_U8, s8: PROP_S8)}
static const PropPool prop_pool[VM_P_COUNT] = {
    [VM_P_X] = POOL(pos_x),
    [VM_P_Y] = POOL(pos_y),
    [VM_P_VX] = POOL(vel_x),
    [VM_P_VY] = POOL(vel_y),
    [VM_P_SPR] = POOL(spr_id),
    [VM_P_FRAME] = POOL(spr_frame),
    [VM_P_FLAGS] = POOL(spr_flags),
    [VM_P_ANGLE] = POOL(spr_angle),
    [VM_P_DEPTH] = POOL(spr_depth),
    [VM_P_SCALE] = POOL(spr_scale),
    [VM_P_BODY_W] = POOL(body_w),
    [VM_P_BODY_H] = POOL(body_h),
    [VM_P_TAGS] = {NULL, PROP_SPECIAL},
    [VM_P_ANIM_TIME] = POOL(spr_anim_time),
    [VM_P_ANIM_STEP] = POOL(spr_anim_step),
    [VM_P_BODY_BOUNCE] = POOL(body_bounce),
    [VM_P_BODY_FRICTION] = POOL(body_friction),
    [VM_P_BODY_MAX_FALL] = POOL(body_max_fall),
    [VM_P_BODY_GRAVITY] = POOL(body_gravity),
    [VM_P_BODY_CONTACT] = POOL(body_contact),
    [VM_P_OBJECT] = {NULL, PROP_SPECIAL},
};
#undef POOL

// Element i of a pool, as a cell; and a cell stored there, truncated to the
// element's type.
static inline __attribute__((always_inline)) s32 pool_read(const PropPool* p, u32 i) {
    switch (p->kind) {
    case PROP_S32:
        return ((const s32*)p->pool)[i];
    case PROP_U16:
        return ((const u16*)p->pool)[i];
    case PROP_S16:
        return ((const s16*)p->pool)[i];
    case PROP_U8:
        return ((const u8*)p->pool)[i];
    default:
        return ((const s8*)p->pool)[i];
    }
}

static inline __attribute__((always_inline)) void pool_write(const PropPool* p, u32 i, s32 value) {
    switch (p->kind) {
    case PROP_S32:
        ((s32*)p->pool)[i] = value;
        break;
    case PROP_U16:
    case PROP_S16:
        ((u16*)p->pool)[i] = (u16)value;
        break;
    default:
        ((u8*)p->pool)[i] = (u8)value;
        break;
    }
}

static s32 get_prop(u32 i, u32 prop) {
    switch (prop) {
    case VM_P_X:
        return pos_x[i];
    case VM_P_Y:
        return pos_y[i];
    case VM_P_VX:
        return vel_x[i];
    case VM_P_VY:
        return vel_y[i];
    case VM_P_SPR:
        return spr_id[i];
    case VM_P_FRAME:
        return spr_frame[i];
    case VM_P_FLAGS:
        return spr_flags[i];
    case VM_P_ANGLE:
        return spr_angle[i];
    case VM_P_DEPTH:
        return spr_depth[i];
    case VM_P_SCALE:
        return spr_scale[i];
    case VM_P_BODY_W:
        return body_w[i];
    case VM_P_BODY_H:
        return body_h[i];
    case VM_P_TAGS:
        return (s32)(ent_mask[i] >> TAG_SHIFT & TAG_BITS);
    case VM_P_ANIM_TIME:
        return spr_anim_time[i];
    case VM_P_ANIM_STEP:
        return spr_anim_step[i];
    case VM_P_BODY_BOUNCE:
        return body_bounce[i];
    case VM_P_BODY_FRICTION:
        return body_friction[i];
    case VM_P_BODY_MAX_FALL:
        return body_max_fall[i];
    case VM_P_BODY_GRAVITY:
        return body_gravity[i];
    case VM_P_BODY_CONTACT:
        return body_contact[i];
    case VM_P_OBJECT: // e is alive in slot i, so a binding there still attached is e's
        return attached(i) ? bound_object[i] : -1;
    default: // an instance field (prop_slot checked)
        return fields[i][prop - VM_P_FIELD0];
    }
}

// What a read of `prop` gives for prop_slot's answer i: the property, or for
// -1 what reads 0 ... except VM_P_OBJECT, since no entity is attached to no
// object: -1, never object 0's number.
static s32 prop_read(int i, u32 prop) {
    return i >= 0 ? get_prop((u32)i, prop) : prop == VM_P_OBJECT ? -1 : 0;
}

// Stores the cell in the property's array, truncated to its type.
static void set_prop(u32 i, u32 prop, s32 value) {
    switch (prop) {
    case VM_P_X:
        pos_x[i] = value;
        break;
    case VM_P_Y:
        pos_y[i] = value;
        break;
    case VM_P_VX:
        vel_x[i] = value;
        break;
    case VM_P_VY:
        vel_y[i] = value;
        break;
    case VM_P_SPR:
        spr_id[i] = (u16)value;
        break;
    case VM_P_FRAME:
        spr_frame[i] = (u8)value;
        break;
    case VM_P_FLAGS:
        spr_flags[i] = (u16)value;
        break;
    case VM_P_ANGLE:
        spr_angle[i] = (u16)value;
        break;
    case VM_P_DEPTH:
        spr_depth[i] = (s16)value;
        break;
    case VM_P_SCALE:
        spr_scale[i] = (s16)value;
        break;
    case VM_P_BODY_W:
        body_w[i] = (u8)value;
        break;
    case VM_P_BODY_H:
        body_h[i] = (u8)value;
        break;
    case VM_P_TAGS: // only the game's components: C_ALIVE and the engine's stay
        ent_mask[i] = (ent_mask[i] & ~(TAG_BITS << TAG_SHIFT)) | ((u32)value & TAG_BITS)
                                                                     << TAG_SHIFT;
        break;
    case VM_P_ANIM_TIME:
        spr_anim_time[i] = (u8)value;
        break;
    case VM_P_ANIM_STEP:
        spr_anim_step[i] = (u8)value;
        break;
    case VM_P_BODY_BOUNCE:
        body_bounce[i] = (u8)value;
        break;
    case VM_P_BODY_FRICTION:
        body_friction[i] = (u8)value;
        break;
    case VM_P_BODY_MAX_FALL:
        body_max_fall[i] = (u16)value;
        break;
    case VM_P_BODY_GRAVITY:
        body_gravity[i] = (s8)value;
        break;
    case VM_P_BODY_CONTACT: // read-only: SETP refuses them before they get here
    case VM_P_OBJECT:
        break;
    default: // an instance field (prop_slot checked)
        fields[i][prop - VM_P_FIELD0] = value;
        break;
    }
}

// SPAWN: creates an entity of the object at (x, y), attaches it (queueing its
// Create) and returns it; ENTITY_NONE (warning) if the object or a free entity
// is missing.
static Entity spawn(u32 object, s32 x, s32 y, u32 at) {
    (void)at; // only for warnings
    if (object >= object_count) {
        WARN_ONCE(WARN_SPAWN_OBJECT, "vm: SPAWN at 0x%x: no object %u (the blob has %u)", at,
                  object, object_count);
        return ENTITY_NONE;
    }
    const u8* record = object_record(object);
    u32 mask = le32(record);
    Entity e = entity_create(mask);
    if (e == ENTITY_NONE) {
        WARN_ONCE(WARN_SPAWN_FULL, "vm: SPAWN at 0x%x: no free entity (all %d in use); pushes 0",
                  at, MAX_ENT);
        return ENTITY_NONE;
    }
    u32 i = entity_index(e);
    pos_x[i] = x;
    pos_y[i] = y;
    if (mask & C_SPR)
        spr_id[i] = (u16)le16(record + 4);
    bind(e, object);
    return e;
}

// NEXTI: the next attached instance of the object after the entity in `cell`,
// in slot order (no entity: from the first slot), or ENTITY_NONE. Slots, not
// handles, are compared, so an instance killed meanwhile still leads on.
static Entity next_instance(u32 object, s32 cell, u32 at) {
    (void)at; // only for warnings
    if (object >= object_count) {
        WARN_ONCE(WARN_NEXTI_OBJECT, "vm: NEXTI at 0x%x: no object %u (the blob has %u); pushes 0",
                  at, object, object_count);
        return ENTITY_NONE;
    }
    Entity e = cell_entity(cell);
    for (u32 slot = e == ENTITY_NONE ? 0 : entity_index(e) + 1u; slot < MAX_ENT; slot++) {
        if (bound_object[slot] == object && attached(slot))
            return bound[slot];
    }
    return ENTITY_NONE;
}

// WAIT_ANIM can wait for e: it has C_SPR | C_ANIM and a one-shot sprite.
// Checked when WAIT_ANIM runs and on every resume pass while it waits.
static bool anim_waitable(Entity e) {
    if (!serval_entity_alive(e))
        return false;
    u32 i = entity_index(e);
    if (!ent_has(i, C_SPR | C_ANIM))
        return false;
    u32 id = spr_id[i];
    const SpriteAsset* sprite = id < serval_sprite_count ? serval_sprite_table[id] : NULL;
    return serval_plausible_pointer(sprite) && (sprite->flags & SPRITE_ASSET_ANIM_ONCE);
}

// --- Arrays ------------------------------------------------------------------

// Array n's 8-byte record, or NULL (warning) if the blob has no array n.
static const u8* array_record(u32 n, u32 at) {
    (void)at; // only for warnings
    if (n >= array_count) {
        WARN_ONCE(WARN_ARRAY,
                  "vm: LDA/STA/LEN at 0x%x: no array %u (the blob has %u); reads 0, writes nothing",
                  at, n, array_count);
        return NULL;
    }
    return blob + array_table + n * VM_ARRAY_RECORD_SIZE;
}

// True if i is an index of the array (warning if not).
static bool array_index_ok(const u8* record, u32 n, s32 i, u32 at) {
    (void)n, (void)at; // only for warnings
    u32 length = le16(record);
    if (i >= 0 && (u32)i < length)
        return true;
    WARN_ONCE(WARN_ARRAY_INDEX,
              "vm: LDA/STA at 0x%x: index %d is outside array %u (length %u; indices start at "
              "0); reads 0, writes nothing",
              at, (int)i, n, length);
    return false;
}

// Element i (in range) of an array.
static s32 array_get(const u8* record, u32 i) {
    u32 kind = record[2];
    u32 offset = le32(record + 4);
    if (kind == VM_ARRAY_RAM)
        return array_cells[offset + i];
    const u8* p = blob + offset + i * element_size[kind];
    switch (kind) {
    case VM_ARRAY_S8:
        return (s8)p[0];
    case VM_ARRAY_U8:
        return p[0];
    case VM_ARRAY_S16:
        return (s16)le16(p);
    case VM_ARRAY_U16:
        return (s32)le16(p);
    default: // VM_ARRAY_S32
        return (s32)le32(p);
    }
}

// --- Engine calls ------------------------------------------------------------

// Arguments per VM_SYS_* call (at most SYS_MAX_ARGS), and the calls that push a
// result. A call appended to vm.h without an entry here would silently take no
// arguments.
#define SYS_MAX_ARGS 5
static const u8 sys_arity[VM_SYS_COUNT] = {
    1, 1, 0, 0, 0, 2, 3, 2, 1, 1, 1, 3, 4, 1, 4, 4, 3, //
    2, 0, 0, 0, 0, 0, 1, 1, 1, 5, 1, 1, 0, 1,          // sound: music_play to sfx_set_volume
    2, 3, 2, 4,                                        // map: map_cell to map_tags_in
    0, 1, 2,                                           // text: text_clear to text_print_centered
    1, 1, 1, 2,                                        // random_seed, then trig: fx_sin to angle_of
    3, 3, 1, 1, 1,                                     // saves: save_write to save_slot_size
    5, 3, 4, 2, 1, 3,                                  // text: print_format to set_style_color
    0,                                                 // music_ticks
};
_Static_assert(VM_SYS_COUNT == 54, "add the new call to sys_arity, SYS_RETURNS and sys_call");
// A mask of 64 bits since the calls passed 32; SYS_RESULT(fn) tests it.
#define SYS_RETURNS                                                                                \
    (1ull << VM_SYS_RANDOM_RANGE | 1ull << VM_SYS_BUTTON_DOWN | 1ull << VM_SYS_BUTTON_PRESSED |    \
     1ull << VM_SYS_MUSIC_PLAYING | 1ull << VM_SYS_MUSIC_PAUSED | 1ull << VM_SYS_SFX_PLAY |        \
     1ull << VM_SYS_SFX_PLAY_EX | 1ull << VM_SYS_SFX_PLAYING | 1ull << VM_SYS_MAP_CELL |           \
     1ull << VM_SYS_MAP_COLLISION_AT | 1ull << VM_SYS_MAP_TAGS_IN | 1ull << VM_SYS_FX_SIN |        \
     1ull << VM_SYS_FX_COS | 1ull << VM_SYS_ANGLE_OF | 1ull << VM_SYS_SAVE_WRITE |                 \
     1ull << VM_SYS_SAVE_READ | 1ull << VM_SYS_SAVE_SLOT_VERSION | 1ull << VM_SYS_SAVE_SLOT_SIZE | \
     1ull << VM_SYS_MUSIC_TICKS)
_Static_assert(VM_SYS_COUNT <= 64, "SYS_RETURNS is a mask of 64 bits");
#define SYS_RESULT(fn) ((SYS_RETURNS >> (fn) & 1u) != 0)

// The colors SYS sprite_set_colors and tileset_set_colors pass: `count`
// elements of array n from the first, into sys_colors. NULL (warning) if
// there is no array n, or count is negative, past the array's length or past
// SYS_MAX_COLORS; the call is skipped then.
static const Color* colors_from_array(u32 fn, s32 n, s32 count) {
    const char* name = fn == VM_SYS_SPRITE_SET_COLORS ? "sprite_set_colors" : "tileset_set_colors";
    (void)name; // only in warnings
    if (n < 0 || (u32)n >= array_count) {
        WARN_ONCE(WARN_COLORS_ARRAY, "vm: SYS %s: no array %d (the blob has %u); nothing changes",
                  name, (int)n, array_count);
        return NULL;
    }
    const u8* record = blob + array_table + (u32)n * VM_ARRAY_RECORD_SIZE;
    u32 length = le16(record);
    if (count < 0 || (u32)count > length || count > SYS_MAX_COLORS) {
        WARN_ONCE(WARN_COLORS_COUNT,
                  "vm: SYS %s: %d colors, but array %d has %u elements (and a call writes at "
                  "most %d); nothing changes",
                  name, (int)count, (int)n, length, SYS_MAX_COLORS);
        return NULL;
    }
    for (u32 i = 0; i < (u32)count; i++)
        sys_colors[i] = (Color)array_get(record, i);
    return sys_colors;
}

// sound: tracker music and sampled effects (audio.h's music_* and sfx_*).
// Their arguments, put in their C parameters' ranges for vm_platform.c to
// cast (vm.md "Engine calls"): an ID outside a u16 is 0xFFFF, which no sound
// bank has (music_play and sfx_play warn, as for any ID the bank lacks); a
// handle outside a u16 is SFX_NONE, which names no effect (nothing happens,
// as for a stale handle); a speed below 0 is 1 and one past a u16 is 0xFFFF
// (music_set_speed clamps both to 50-200 and warns; 0 still means 100);
// loop is 1 for any nonzero cell; the pitch, a FIXED, passes as it is
// (sfx_play_ex clamps it). A volume, pan or priority outside its range is
// clamped, with a warning (once per kind): no value of its C type is wrong,
// so the C function can't warn.
//
// A cell as a u16 argument (an ID, a handle, a metatile): the cell if a u16
// holds it, else `outside`, a value that names nothing.
static s32 u16_or(s32 value, s32 outside) {
    return value >= 0 && value <= 0xFFFF ? value : outside;
}

// Clamps a sound call's argument to lo-hi, warning once per kind of problem
// (release builds have neither the kinds nor the warnings).
#define SOUND_CLAMP(arg, lo, hi, problem, call, what)                                              \
    do {                                                                                           \
        s32 to_ = (arg) < (lo) ? (lo) : (arg) > (hi) ? (hi) : (arg);                               \
        if (to_ != (arg))                                                                          \
            WARN_ONCE(problem, "vm: SYS %s: %s %d is outside %d to %d; it plays at %d", call,      \
                      what, (int)(arg), (int)(lo), (int)(hi), (int)to_);                           \
        (arg) = to_;                                                                               \
    } while (0)

static s32 sound_call(u32 fn, const s32* args) {
    s32 a[SYS_MAX_ARGS];
    for (u32 k = 0; k < SYS_MAX_ARGS; k++)
        a[k] = args[k];
    switch (fn) {
    case VM_SYS_MUSIC_PLAY:
        a[0] = u16_or(a[0], 0xFFFF);
        a[1] = a[1] != 0;
        break;
    case VM_SYS_MUSIC_SET_VOLUME:
        SOUND_CLAMP(a[0], 0, 255, WARN_SOUND_VOLUME, "music_set_volume", "volume");
        break;
    case VM_SYS_MUSIC_SET_SPEED:
        a[0] = a[0] < 0 ? 1 : u16_or(a[0], 0xFFFF);
        break;
    case VM_SYS_SFX_PLAY:
        a[0] = u16_or(a[0], 0xFFFF);
        break;
    case VM_SYS_SFX_PLAY_EX:
        a[0] = u16_or(a[0], 0xFFFF);
        SOUND_CLAMP(a[1], 0, 255, WARN_SOUND_VOLUME, "sfx_play_ex", "volume");
        SOUND_CLAMP(a[2], -128, 127, WARN_SOUND_PAN, "sfx_play_ex", "pan");
        SOUND_CLAMP(a[4], 0, 255, WARN_SOUND_PRIORITY, "sfx_play_ex", "priority");
        break;
    case VM_SYS_SFX_STOP:
    case VM_SYS_SFX_PLAYING:
        a[0] = u16_or(a[0], SFX_NONE);
        break;
    case VM_SYS_SFX_SET_VOLUME:
        SOUND_CLAMP(a[0], 0, 255, WARN_SOUND_VOLUME, "sfx_set_volume", "volume");
        break;
    default: // no arguments
        break;
    }
    return serval_vm_platform_call(fn, a, NULL);
}

// True if text_format can print s with two integers and nothing else: at most
// two conversions, each of %d %i %u %x %c with flags - and 0 and a width, and
// %% anywhere. A blob could hold anything; a %s would read an integer as a
// pointer. svlua.py refuses the rest at compile time, and counts the values.
static bool format_is_safe(const char* s) {
    u32 conversions = 0;
    for (; *s; s++) {
        if (*s != '%')
            continue;
        s++;
        if (*s == '%')
            continue;
        while (*s == '-' || (*s >= '0' && *s <= '9'))
            s++;
        if (*s != 'd' && *s != 'i' && *s != 'u' && *s != 'x' && *s != 'c')
            return false; // the string's end included: s stays on its NUL
        if (++conversions > 2)
            return false;
    }
    return true;
}

// The save calls: a RAM array's cells are the data (4 bytes each, as they are
// in memory: the same on every platform). Refused with a warning, the array
// and the slot untouched: no vm_use_saves(); no such array, or a ROM one; a
// version a u16 doesn't hold, which a cast would make another version. The
// rest (a bad slot, a size past the capacity) is C's to check and warn about.
// The one call through the pointer, named so that web builds can tell Asyncify
// it never waits for a frame (cmake/Serval.cmake); inlined, Asyncify would see
// an indirect call in sys_call and instrument the whole interpreter.
__attribute__((noinline)) s32 serval_vm_save_call(u32 fn, u32 slot, void* data, u32 size,
                                                  u16 version) {
    return serval_vm_save(fn, slot, data, size, version);
}

static s32 save_call(u32 fn, const s32* args) {
    s32 refused = fn == VM_SYS_SAVE_READ ? SAVE_EMPTY : 0;
    if (!serval_vm_save) {
        WARN_ONCE(WARN_SAVE_UNUSED,
                  "vm: a script calls SYS %u, a save call, and the game hasn't called "
                  "vm_use_saves(); nothing is saved or read",
                  fn);
        return refused;
    }
    if (fn != VM_SYS_SAVE_WRITE && fn != VM_SYS_SAVE_READ)
        return serval_vm_save_call(fn, (u32)args[0], NULL, 0, 0);
    s32 n = args[1];
    const u8* record =
        n >= 0 && (u32)n < array_count ? blob + array_table + (u32)n * VM_ARRAY_RECORD_SIZE : NULL;
    if (!record || record[2] != VM_ARRAY_RAM) {
        WARN_ONCE(WARN_SAVE_ARRAY,
                  "vm: a save call takes a RAM array, and array %d %s; nothing is saved or read",
                  (int)n, record ? "is in ROM" : "isn't in the blob");
        return refused;
    }
    if (args[2] < 0 || args[2] > 0xFFFF) {
        WARN_ONCE(WARN_SAVE_VERSION,
                  "vm: a save's version is 0 to 65535, and this is %d; nothing is saved or read",
                  (int)args[2]);
        return refused;
    }
    return serval_vm_save_call(fn, (u32)args[0], &array_cells[le32(record + 4)],
                               le16(record) * (u32)sizeof(s32), (u16)args[2]);
}

static s32 sys_call(u32 fn, const s32* args) {
    switch (fn) {
    case VM_SYS_CAMERA_SET:
        camera_set(args[0], args[1]);
        return 0;
    case VM_SYS_RANDOM_RANGE:
        return random_range(args[0], args[1]);
    case VM_SYS_PATH_START: {
        s32 index = args[1];
        const Path* path = NULL;
        if (serval_plausible_pointer(bindings.paths) && index >= 0 &&
            (u32)index < bindings.path_count)
            path = bindings.paths[index];
        if (!serval_plausible_pointer(path)) {
            WARN_ONCE(WARN_PATH,
                      "vm: SYS path_start: path %d is not bound (%u paths; vm_bind sets them); "
                      "not started",
                      (int)index, (u32)bindings.path_count);
            return 0;
        }
        path_start(cell_entity(args[0]), path, (u32)args[2]);
        return 0;
    }
    case VM_SYS_PATH_STOP:
        path_stop(cell_entity(args[0]));
        return 0;
    case VM_SYS_PSG_MUSIC_PLAY: {
        s32 index = args[0];
        const PsgSong* song = NULL;
        if (serval_plausible_pointer(bindings.psg_songs) && index >= 0 &&
            (u32)index < bindings.psg_song_count)
            song = bindings.psg_songs[index];
        if (!serval_plausible_pointer(song)) {
            WARN_ONCE(WARN_SONG,
                      "vm: SYS psg_music_play: song %d is not bound (%u songs; vm_bind's "
                      "psg_songs); not played",
                      (int)index, (u32)bindings.psg_song_count);
            return 0;
        }
        return serval_vm_platform_call(fn, args, song);
    }
    case VM_SYS_TEXT_PRINT: {
        const char* s = string_at(args[2]);
        return s ? serval_vm_platform_call(fn, args, s) : 0;
    }
    case VM_SYS_SPRITE_SET_COLORS:
    case VM_SYS_TILESET_SET_COLORS: {
        u32 at = fn == VM_SYS_SPRITE_SET_COLORS ? 2 : 1; // the array, then the count
        const Color* colors = colors_from_array(fn, args[at], args[at + 1]);
        return colors ? serval_vm_platform_call(fn, args, colors) : 0;
    }
    // sound: the arguments in their C parameters' ranges (sound_call)
    case VM_SYS_MUSIC_PLAY:
    case VM_SYS_MUSIC_SET_VOLUME:
    case VM_SYS_MUSIC_SET_SPEED:
    case VM_SYS_SFX_PLAY:
    case VM_SYS_SFX_PLAY_EX:
    case VM_SYS_SFX_STOP:
    case VM_SYS_SFX_PLAYING:
    case VM_SYS_SFX_SET_VOLUME:
        return sound_call(fn, args);
    // the map: portable, made here (map.h). The results are a u16 and two
    // u8s, so never negative. A metatile outside a u16 is 0xFFFF, which no
    // layer has (metatile_count is a u16): map_set_cell warns and ignores it,
    // rather than setting another metatile once truncated.
    case VM_SYS_MAP_CELL:
        return map_cell(args[0], args[1]);
    case VM_SYS_MAP_SET_CELL:
        map_set_cell(args[0], args[1], (u16)u16_or(args[2], 0xFFFF));
        return 0;
    case VM_SYS_MAP_COLLISION_AT:
        return map_collision_at(args[0], args[1]);
    case VM_SYS_MAP_TAGS_IN:
        return map_tags_in(args[0], args[1], args[2], args[3]);
    // text: on is 1 for any nonzero cell; the text is a string of the blob
    case VM_SYS_TEXT_SET_SHADOW: {
        s32 on[SYS_MAX_ARGS] = {args[0] != 0, 0, 0, 0, 0};
        return serval_vm_platform_call(fn, on, NULL);
    }
    case VM_SYS_TEXT_PRINT_CENTERED: {
        const char* s = string_at(args[1]);
        return s ? serval_vm_platform_call(fn, args, s) : 0;
    }
    case VM_SYS_TEXT_PRINT_LINE: {
        const char* s = string_at(args[2]);
        return s ? serval_vm_platform_call(fn, args, s) : 0;
    }
    case VM_SYS_TEXT_PRINT_FORMAT: {
        const char* s = string_at(args[4]);
        if (!s)
            return 0;
        if (!format_is_safe(s)) {
            WARN_ONCE(WARN_TEXT_FORMAT,
                      "vm: SYS text_print_format: \"%s\" isn't a format of at most two integers "
                      "(%%d %%i %%u %%x %%c, flags - and 0, a width); nothing is printed",
                      s);
            return 0;
        }
        return serval_vm_platform_call(fn, args, s);
    }
    // random_seed and trigonometry: portable, made here. An angle is its low
    // 16 bits, as C's u16 argument takes it (a turn is 65536); angle_of's
    // result is a u16, never negative.
    case VM_SYS_RANDOM_SEED:
        random_seed((u32)args[0]);
        return 0;
    case VM_SYS_FX_SIN:
        return fx_sin((u16)args[0]);
    case VM_SYS_FX_COS:
        return fx_cos((u16)args[0]);
    case VM_SYS_ANGLE_OF:
        return angle_of(args[0], args[1]);
    case VM_SYS_SAVE_WRITE:
    case VM_SYS_SAVE_READ:
    case VM_SYS_SAVE_ERASE:
    case VM_SYS_SAVE_SLOT_VERSION:
    case VM_SYS_SAVE_SLOT_SIZE:
        return save_call(fn, args);
    default:
        return serval_vm_platform_call(fn, args, NULL);
    }
}

// --- Arithmetic --------------------------------------------------------------

// LSH: Lua's shift. Left by b, or logically right by -b; 32 or more either way
// shifts everything out.
static s32 lua_shift(s32 a, s32 b) {
    if (b >= 32 || b <= -32)
        return 0;
    return b >= 0 ? (s32)((u32)a << b) : (s32)((u32)a >> (u32)-b);
}

// IDIV and IMOD: Lua's floored // and % (b not 0). The truncating results,
// corrected toward negative infinity when the signs differ and the remainder
// isn't 0.
static s32 floored(u32 op, s32 a, s32 b) {
    if (b == -1) // INT32_MIN / -1 overflows in C: wrap it here
        return op == VM_OP_IDIV ? (s32)(0u - (u32)a) : 0;
    s32 q = a / b, m = a % b;
    if (m != 0 && (m ^ b) < 0) {
        q -= 1;
        m += b;
    }
    return op == VM_OP_IDIV ? q : m;
}

// --- Interpreter -------------------------------------------------------------

// The common ops, as ARM code in IWRAM on the GBA: execute() below is Thumb
// code in ROM, where fetching and dispatching an op costs more than most ops
// do. fast_ops() runs ops from r->pc for as long as each is one of those it
// knows and nothing about it is out of the ordinary; it stops in front of the
// first op that isn't (another opcode, an operand or a jump past the blob, a
// stack that would overflow or underflow, a local outside the frame, an entity
// that isn't alive, the budget spent ...), having changed nothing for it, and
// execute() runs that op as it always did, warnings and all. So an op means
// what execute() says it means: this is the same thing, sooner. It calls
// nothing (a leaf: no division, no engine call).
typedef struct {
    u32 pc, sp, fp, left;
} FastRegisters;

SERVAL_EWRAM_BSS bool serval_vm_plain_ops; // tests: the fast ops are not used

// (Unoptimized, it would take twice the IWRAM, which Debug builds are short
// of: there it is Thumb code in ROM like the rest. Its loops must stay loops:
// a call to memset from here would be a call into ROM.)
#if defined(SERVAL_GBA) && defined(__OPTIMIZE__)
#define FAST_OPS_CODE                                                                              \
    __attribute__((section(".iwram.text.vm_fast_ops"), long_call, target("arm"), noinline,         \
                   optimize("O2", "no-tree-loop-distribute-patterns")))
#else
#define FAST_OPS_CODE
#endif

// The slot of the live entity a cell names for GETP or SETP of `prop` here, or
// -1 to leave the op to execute(): no live entity, a property that is no pool
// element, a field of an entity that isn't attached (or whose binding is
// another's, which attached() clears) and, where there are warnings, an
// entity without the property's component.
static inline __attribute__((always_inline)) int fast_prop_slot(s32 cell, u32 prop) {
    if (cell < 0 || cell > 0xFFFF || !serval_entity_alive((Entity)cell))
        return -1;
    u32 i = entity_index((Entity)cell);
    if (prop < VM_P_COUNT) {
        if (prop_pool[prop].kind == PROP_SPECIAL)
            return -1;
#ifdef SERVAL_DEBUG
        if (!ent_has(i, prop_component[prop]))
            return -1;
#endif
        return (int)i;
    }
    if (prop - VM_P_FIELD0 >= VM_FIELDS || bound[i] != (Entity)cell)
        return -1;
    return (int)i;
}

static FAST_OPS_CODE void fast_ops(Context* c, const u8* code, u32 size, FastRegisters* r) {
    s32* const st = c->stack;
    s32* const floor = st + c->r.base;
    s32* const limit = st + VM_STACK;
    const u8* const end = code + size;
    const u8* ip = code + r->pc; // the op: nothing moves until it has run
    s32* top = st + r->sp;
    s32* frame = st + r->fp;
    u32 left = r->left;

#define OPERANDS(n)                                                                                \
    if (avail <= (n))                                                                              \
    goto leave
#define HOLDS(n)                                                                                   \
    if ((u32)(top - floor) < (n))                                                                  \
    goto leave
#define ROOM1()                                                                                    \
    if (top == limit)                                                                              \
    goto leave
#define BINARY(expr)                                                                               \
    {                                                                                              \
        HOLDS(2);                                                                                  \
        s32 b = top[-1], a = top[-2];                                                              \
        top--;                                                                                     \
        top[-1] = (expr);                                                                          \
        ip += 1;                                                                                   \
        break;                                                                                     \
    }

    while (left) {
        u32 avail = (u32)(end - ip); // bytes of blob from the opcode on
        if (ip >= end)
            goto leave;
        switch (ip[0]) {
        case VM_OP_PUSH8:
            OPERANDS(1);
            ROOM1();
            *top++ = (s8)ip[1];
            ip += 2;
            break;
        case VM_OP_PUSH16:
            OPERANDS(2);
            ROOM1();
            *top++ = (s16)le16(ip + 1);
            ip += 3;
            break;
        case VM_OP_PUSH32:
            OPERANDS(4);
            ROOM1();
            *top++ = (s32)le32(ip + 1);
            ip += 5;
            break;
        case VM_OP_DUP:
            HOLDS(1);
            ROOM1();
            top[0] = top[-1];
            top++;
            ip += 1;
            break;
        case VM_OP_DROP:
            HOLDS(1);
            top--;
            ip += 1;
            break;
        case VM_OP_LDG:
            OPERANDS(1);
            ROOM1();
            *top++ = globals[ip[1]];
            ip += 2;
            break;
        case VM_OP_STG:
            OPERANDS(1);
            HOLDS(1);
            globals[ip[1]] = *--top;
            ip += 2;
            break;
        case VM_OP_LDL: {
            OPERANDS(1);
            ROOM1();
            s32 n = ip[1];
            if (n >= top - frame)
                goto leave;
            *top++ = frame[n];
            ip += 2;
            break;
        }
        case VM_OP_STL: {
            OPERANDS(1);
            HOLDS(1);
            s32 n = ip[1];
            if (n >= top - 1 - frame)
                goto leave;
            frame[n] = *--top;
            ip += 2;
            break;
        }
        case VM_OP_ADD:
            BINARY((s32)((u32)a + (u32)b))
        case VM_OP_SUB:
            BINARY((s32)((u32)a - (u32)b))
        case VM_OP_MUL:
            BINARY((s32)((u32)a * (u32)b))
        case VM_OP_AND:
            BINARY(a & b)
        case VM_OP_OR:
            BINARY(a | b)
        case VM_OP_EQ:
            BINARY(a == b)
        case VM_OP_NE:
            BINARY(a != b)
        case VM_OP_LT:
            BINARY(a < b)
        case VM_OP_LE:
            BINARY(a <= b)
        case VM_OP_GT:
            BINARY(a > b)
        case VM_OP_GE:
            BINARY(a >= b)
        case VM_OP_NEG:
            HOLDS(1);
            top[-1] = (s32)(0u - (u32)top[-1]);
            ip += 1;
            break;
        case VM_OP_LNOT:
            HOLDS(1);
            top[-1] = top[-1] == 0;
            ip += 1;
            break;
        // A jump or call to outside the blob is execute()'s to make: its next
        // fetch reports it.
        case VM_OP_JMP: {
            OPERANDS(2);
            u32 target = (u32)(ip - code) + 3 + (u32)(s32)(s16)le16(ip + 1);
            if (target >= size)
                goto leave;
            ip = code + target;
            break;
        }
        case VM_OP_JZ:
        case VM_OP_JNZ: {
            OPERANDS(2);
            HOLDS(1);
            bool zero = top[-1] == 0;
            if (ip[0] == VM_OP_JZ ? zero : !zero) {
                u32 target = (u32)(ip - code) + 3 + (u32)(s32)(s16)le16(ip + 1);
                if (target >= size)
                    goto leave;
                ip = code + target;
            } else {
                ip += 3;
            }
            top--;
            break;
        }
        case VM_OP_CALL: {
            OPERANDS(4);
            u32 cp = c->r.cp;
            u32 target = le32(ip + 1);
            if (cp == VM_CALLS || target >= size)
                goto leave;
            c->call_pc[cp] = (u32)(ip - code) + 5;
            c->call_fp[cp] = (u8)(frame - st);
            c->r.cp = (u8)(cp + 1);
            frame = top;
            ip = code + target;
            break;
        }
        case VM_OP_RET:
        case VM_OP_RETV: {
            u32 cp = c->r.cp;
            if (cp == 0) // the handler's end
                goto leave;
            u32 back = c->call_pc[cp - 1];
            if (back > size)
                goto leave;
            if (ip[0] == VM_OP_RETV) {
                HOLDS(1);
                if (frame == limit) // no room for the value
                    goto leave;
                s32 value = top[-1];
                top = frame;
                *top++ = value;
            } else {
                top = frame;
            }
            c->r.cp = (u8)(cp - 1);
            frame = st + c->call_fp[cp - 1];
            ip = code + back;
            break;
        }
        case VM_OP_ENTER: {
            OPERANDS(2);
            u32 p = ip[1], n = ip[2];
            HOLDS(p);
            if ((u32)(limit - top) < n)
                goto leave;
            frame = top - p;
            for (s32* stop = top + n; top != stop; top++)
                *top = 0;
            ip += 3;
            break;
        }
        case VM_OP_SELF: {
            ROOM1();
            Entity self = c->self;
            if (self == ENTITY_NONE) // a thread: execute() warns
                goto leave;
            *top++ = self;
            ip += 1;
            break;
        }
        case VM_OP_GETP: {
            OPERANDS(1);
            HOLDS(1);
            u32 prop = ip[1];
            int i = fast_prop_slot(top[-1], prop);
            if (i < 0)
                goto leave;
            top[-1] = prop < VM_P_COUNT ? pool_read(&prop_pool[prop], (u32)i)
                                        : fields[i][prop - VM_P_FIELD0];
            ip += 2;
            break;
        }
        case VM_OP_SETP: {
            OPERANDS(1);
            HOLDS(2);
            u32 prop = ip[1];
            int i = fast_prop_slot(top[-2], prop);
            if (i < 0 || read_only(prop))
                goto leave;
            if (prop < VM_P_COUNT)
                pool_write(&prop_pool[prop], (u32)i, top[-1]);
            else
                fields[i][prop - VM_P_FIELD0] = top[-1];
            top -= 2;
            ip += 2;
            break;
        }
        default:
            goto leave;
        }
        left--;
    }
leave:
    r->pc = (u32)(ip - code);
    r->sp = (u32)(top - st);
    r->fp = (u32)(frame - st);
    r->left = left;

#undef OPERANDS
#undef HOLDS
#undef ROOM1
#undef BINARY
}

// Runs the context's handler until it ends or waits, or until it has run
// VM_OPS_PER_SLICE ops. `reaction`: a reaction, which must not wait (a wait,
// or running past the budget, warns and ends it). Returns the number of ops
// run. `fast`, a constant where this is inlined (execute() and
// serval_vm_execute_fast(), below): the common ops run in fast_ops().
static inline __attribute__((always_inline)) u32 interpret(Context* c, bool reaction, bool fast) {
#ifdef SERVAL_LINK_AGENT
    const u8* code = blob; // debug link: read again after a park (the agent's copy)
    u32 size = blob_size;
#else
    const u8* const code = blob;
    const u32 size = blob_size;
#endif
    s32* const st = c->stack;
    const u32 base = c->r.base;
    u32 pc = c->r.pc;
    u32 sp = c->r.sp;
    u32 fp = c->r.fp;
    // The ops this run may still run (it has run VM_OPS_PER_SLICE - left):
    // counting down tests the budget in fewer instructions than counting up.
    u32 left = VM_OPS_PER_SLICE;
    u32 at = pc; // the current op's offset, for warnings
    (void)at;    // (release builds have none)
    c->r.state = CTX_RUNNING;
    forget_checked(); // entities may have died since the last run

// pc is at most size here (the opcode at pc - 1 was inside the blob).
#define OPERAND(n)                                                                                 \
    if ((n) > size - pc)                                                                           \
    goto escaped
#define NEED(n)                                                                                    \
    if (sp < base + (n))                                                                           \
    goto underflow
#define ROOM(n)                                                                                    \
    if (sp + (n) > VM_STACK)                                                                       \
    goto overflow
#define BINARY(expr)                                                                               \
    do {                                                                                           \
        NEED(2);                                                                                   \
        s32 b = st[--sp], a = st[sp - 1];                                                          \
        st[sp - 1] = (expr);                                                                       \
    } while (0)

    for (;;) {
        if (fast && !serval_vm_plain_ops) {
            // The common ops run there, up to the first op that is left for
            // the switch below.
            FastRegisters r = {pc, sp, fp, left};
            fast_ops(c, code, size, &r);
            pc = r.pc;
            sp = r.sp;
            fp = r.fp;
            left = r.left;
        }
        at = pc;
        if (pc >= size)
            goto escaped;
        if (!left)
            goto budget;
        left--;
        u32 op = code[pc++];
#ifdef SERVAL_LINK_AGENT
    dispatch: // debug link: a breakpoint's displaced opcode runs from here
#endif
        switch (op) {
        case VM_OP_NOP:
            break;
        case VM_OP_HALT:
            goto ended;
        case VM_OP_PUSH8:
            OPERAND(1);
            ROOM(1);
            st[sp++] = (s8)code[pc];
            pc += 1;
            break;
        case VM_OP_PUSH16:
            OPERAND(2);
            ROOM(1);
            st[sp++] = (s16)le16(code + pc);
            pc += 2;
            break;
        case VM_OP_PUSH32:
            OPERAND(4);
            ROOM(1);
            st[sp++] = (s32)le32(code + pc);
            pc += 4;
            break;
        case VM_OP_DUP:
            NEED(1);
            ROOM(1);
            st[sp] = st[sp - 1];
            sp++;
            break;
        case VM_OP_DROP:
            NEED(1);
            sp--;
            break;
        case VM_OP_SWAP: {
            NEED(2);
            s32 t = st[sp - 1];
            st[sp - 1] = st[sp - 2];
            st[sp - 2] = t;
            break;
        }
        case VM_OP_LDG:
            OPERAND(1);
            ROOM(1);
            st[sp++] = globals[code[pc]];
            pc += 1;
            break;
        case VM_OP_STG:
            OPERAND(1);
            NEED(1);
            globals[code[pc]] = st[--sp];
            pc += 1;
            break;
        // Locals are the frame's cells: fp + n, below the stack top.
        case VM_OP_LDL: {
            OPERAND(1);
            ROOM(1);
            u32 n = code[pc];
            pc += 1;
            if (fp + n < sp) {
                st[sp] = st[fp + n];
            } else {
                WARN_ONCE(WARN_LOCAL,
                          "vm: LDL/STL at 0x%x: local %u is outside the frame (%d cells; ENTER "
                          "makes locals); reads 0, writes nothing",
                          at, n, (int)sp - (int)fp);
                st[sp] = 0;
            }
            sp++;
            break;
        }
        case VM_OP_STL: {
            OPERAND(1);
            NEED(1);
            u32 n = code[pc];
            pc += 1;
            s32 value = st[--sp];
            if (fp + n < sp)
                st[fp + n] = value;
            else
                WARN_ONCE(WARN_LOCAL,
                          "vm: LDL/STL at 0x%x: local %u is outside the frame (%d cells; ENTER "
                          "makes locals); reads 0, writes nothing",
                          at, n, (int)sp - (int)fp);
            break;
        }
        case VM_OP_LDA:
        case VM_OP_STA:
        case VM_OP_LEN: {
            OPERAND(2);
            u32 n = le16(code + pc);
            pc += 2;
            if (op == VM_OP_LEN) {
                ROOM(1);
                const u8* record = array_record(n, at);
                st[sp++] = record ? (s32)le16(record) : 0;
            } else if (op == VM_OP_LDA) {
                NEED(1);
                const u8* record = array_record(n, at);
                s32 i = st[sp - 1];
                st[sp - 1] =
                    record && array_index_ok(record, n, i, at) ? array_get(record, (u32)i) : 0;
            } else {
                NEED(2);
                s32 value = st[--sp];
                s32 i = st[--sp];
                const u8* record = array_record(n, at);
                if (!record)
                    break;
                if (record[2] != VM_ARRAY_RAM) {
                    WARN_ONCE(WARN_ARRAY_ROM,
                              "vm: STA at 0x%x: array %u is ROM data, which scripts can't change; "
                              "nothing written",
                              at, n);
                    break;
                }
                if (array_index_ok(record, n, i, at))
                    array_cells[le32(record + 4) + (u32)i] = value;
            }
            break;
        }

        // Arithmetic wraps (two's complement, done in u32: no C undefined
        // behaviour), and dividing by zero gives 0.
        case VM_OP_ADD:
            BINARY((s32)((u32)a + (u32)b));
            break;
        case VM_OP_SUB:
            BINARY((s32)((u32)a - (u32)b));
            break;
        case VM_OP_MUL:
            BINARY((s32)((u32)a * (u32)b));
            break;
        case VM_OP_DIV:
        case VM_OP_MOD:
        case VM_OP_FXDIV:
        case VM_OP_IDIV:
        case VM_OP_IMOD: {
            NEED(2);
            s32 b = st[--sp], a = st[sp - 1];
            s32 r;
            if (b == 0) {
                WARN_ONCE(WARN_DIV_ZERO,
                          "vm: division by zero at 0x%x (DIV, MOD, FXDIV, IDIV or IMOD); gives 0",
                          at);
                r = 0;
            } else if (op == VM_OP_FXDIV) {
                r = (s32)(u32)(uint64_t)((int64_t)a * 256 / b);
            } else if (op == VM_OP_IDIV || op == VM_OP_IMOD) {
                r = floored(op, a, b);
            } else if (b == -1) { // INT32_MIN / -1 overflows in C: wrap it here
                r = op == VM_OP_DIV ? (s32)(0u - (u32)a) : 0;
            } else {
                r = op == VM_OP_DIV ? a / b : a % b;
            }
            st[sp - 1] = r;
            break;
        }
        case VM_OP_NEG:
            NEED(1);
            st[sp - 1] = (s32)(0u - (u32)st[sp - 1]);
            break;
        case VM_OP_FXMUL:
            BINARY((s32)(u32)(uint64_t)(((int64_t)a * b) >> 8));
            break;
        case VM_OP_AND:
            BINARY(a & b);
            break;
        case VM_OP_OR:
            BINARY(a | b);
            break;
        case VM_OP_XOR:
            BINARY(a ^ b);
            break;
        case VM_OP_BNOT:
            NEED(1);
            st[sp - 1] = ~st[sp - 1];
            break;
        case VM_OP_SHL:
            BINARY((s32)((u32)a << ((u32)b & 31)));
            break;
        case VM_OP_SHR: // arithmetic: written so negative values need no
                        // implementation-defined shift
            BINARY(a < 0 ? ~(~a >> ((u32)b & 31)) : a >> ((u32)b & 31));
            break;
        case VM_OP_LNOT:
            NEED(1);
            st[sp - 1] = st[sp - 1] == 0;
            break;
        case VM_OP_LSH:
            BINARY(lua_shift(a, b));
            break;
        case VM_OP_EQ:
            BINARY(a == b);
            break;
        case VM_OP_NE:
            BINARY(a != b);
            break;
        case VM_OP_LT:
            BINARY(a < b);
            break;
        case VM_OP_LE:
            BINARY(a <= b);
            break;
        case VM_OP_GT:
            BINARY(a > b);
            break;
        case VM_OP_GE:
            BINARY(a >= b);
            break;

        // Jumps: rel16 counts from the end of the operand. A target outside
        // the blob is caught by the next fetch (u32 wraparound included).
        case VM_OP_JMP:
            OPERAND(2);
            pc += 2 + (u32)(s32)(s16)le16(code + pc);
            break;
        case VM_OP_JZ:
        case VM_OP_JNZ: {
            OPERAND(2);
            NEED(1);
            u32 target = pc + 2 + (u32)(s32)(s16)le16(code + pc);
            bool zero = st[--sp] == 0;
            bool jump = op == VM_OP_JZ ? zero : !zero;
            pc = jump ? target : pc + 2;
            break;
        }
        // Frames: CALL saves the return point and the caller's frame and
        // starts the callee's at the stack top (its arguments just below);
        // RET drops the whole frame. At the handler's own level (cp 0), RET
        // and RETV end the handler, whatever the stack holds.
        case VM_OP_CALL:
            OPERAND(4);
            if (c->r.cp == VM_CALLS)
                goto call_depth;
            c->call_pc[c->r.cp] = pc + 4;
            c->call_fp[c->r.cp] = (u8)fp;
            c->r.cp++;
            fp = sp;
            pc = le32(code + pc);
            break;
        case VM_OP_RET:
        case VM_OP_RETV: {
            if (c->r.cp == 0)
                goto ended;
            s32 value = 0;
            if (op == VM_OP_RETV) {
                NEED(1);
                value = st[--sp];
            }
            sp = fp;
            c->r.cp--;
            pc = c->call_pc[c->r.cp];
            fp = c->call_fp[c->r.cp];
            if (op == VM_OP_RETV) {
                ROOM(1);
                st[sp++] = value;
            }
            break;
        }
        case VM_OP_ENTER: {
            OPERAND(2);
            u32 p = code[pc], n = code[pc + 1];
            pc += 2;
            NEED(p); // the arguments: in this activation
            ROOM(n);
            fp = sp - p;
            for (u32 k = 0; k < n; k++)
                st[sp++] = 0;
            break;
        }

        case VM_OP_WAIT: {
            NEED(1);
            s32 n = st[--sp];
            if (n <= 0)
                break;
            if (reaction)
                goto reaction_wait;
            c->r.wait_frames = n > 0xFFFF ? 0xFFFF : (u16)n;
            c->r.state = CTX_WAIT_FRAMES;
            goto suspend;
        }
        case VM_OP_WAIT_ANIM:
            if (!anim_waitable(c->self)) {
                WARN_ONCE(WARN_WAIT_ANIM,
                          "vm: WAIT_ANIM at 0x%x: self has no one-shot animation to wait for "
                          "(no C_SPR | C_ANIM, a sprite without SPRITE_ASSET_ANIM_ONCE, or no "
                          "self); not waiting",
                          at);
                break;
            }
            if (anim_finished(c->self))
                break;
            if (reaction)
                goto reaction_wait;
            c->r.state = CTX_WAIT_ANIM;
            goto suspend;
        case VM_OP_WAIT_MOVE:
            if (!path_active(c->self))
                break;
            if (reaction)
                goto reaction_wait;
            c->r.state = CTX_WAIT_MOVE;
            goto suspend;

        case VM_OP_SELF:
            ROOM(1);
            if (c->self == ENTITY_NONE)
                WARN_ONCE(WARN_SELF,
                          "vm: SELF at 0x%x in a thread (vm_start), which has no entity; pushes 0",
                          at);
            st[sp++] = c->self;
            break;
        case VM_OP_OTHER:
            ROOM(1);
            st[sp++] = c->r.other;
            break;
        case VM_OP_GETP: {
            OPERAND(1);
            NEED(1);
            u32 prop = code[pc];
            pc += 1;
            int i = op_prop_slot(prop, st[sp - 1], at);
            st[sp - 1] = prop_read(i, prop);
            break;
        }
        case VM_OP_SETP: {
            OPERAND(1);
            NEED(2);
            u32 prop = code[pc];
            pc += 1;
            s32 value = st[--sp];
            if (read_only_refused(prop, (PropUser){NULL, at})) {
                sp--;
                break;
            }
            int i = op_prop_slot(prop, st[--sp], at);
            if (i >= 0)
                set_prop((u32)i, prop, value);
            break;
        }
        case VM_OP_SPAWN: {
            OPERAND(2);
            NEED(2);
            u32 object = le16(code + pc);
            pc += 2;
            s32 y = st[--sp], x = st[--sp];
            st[sp++] = spawn(object, x, y, at);
            forget_checked(); // a spawn can rebind a slot
            if (c->r.state != CTX_RUNNING)
                return VM_OPS_PER_SLICE - left; // halted from outside (cannot happen today)
            break;
        }
        case VM_OP_KILL: {
            NEED(1);
            s32 cell = st[--sp];
            Entity e = cell_entity(cell);
            // A dead entity is skipped when its Destroy is drained, silently:
            // two scripts killing the same thing is normal. No entity at all
            // is a script bug.
            if (e == ENTITY_NONE)
                WARN_ONCE(WARN_KILL_NONE,
                          "vm: KILL at 0x%x of %d, which is no entity (a failed SPAWN, or a "
                          "variable never set?); ignored",
                          at, (int)cell);
            else
                enqueue(e, ENTITY_NONE, VM_EV_DESTROY);
            forget_checked(); // (destroyed when the queue drains, not here)
            break;
        }
        case VM_OP_NEXTI: {
            OPERAND(2);
            NEED(1);
            u32 object = le16(code + pc);
            pc += 2;
            st[sp - 1] = next_instance(object, st[sp - 1], at);
            if (c->r.state != CTX_RUNNING)
                return VM_OPS_PER_SLICE - left; // halted from outside (cannot happen today)
            break;
        }

        case VM_OP_SYS: {
            OPERAND(1);
            u32 fn = code[pc];
            pc += 1;
            if (fn >= VM_SYS_COUNT) {
                WARN_ONCE(WARN_SYS, "vm: SYS at 0x%x: no engine call %u (0 to %d); halted", at, fn,
                          VM_SYS_COUNT - 1);
                LINK_FAULT(SYS, WARN_SYS); // debug link: FAULT, stop on fault
                goto ended;
            }
            u32 n = sys_arity[fn];
            NEED(n);
            if (n == 0 && SYS_RESULT(fn)) {
                ROOM(1); // a result, and no argument popped to make room for it
            }
            s32 args[SYS_MAX_ARGS] = {0, 0, 0, 0, 0};
            sp -= n;
            for (u32 k = 0; k < n; k++)
                args[k] = st[sp + k];
            s32 result = sys_call(fn, args);
            forget_checked(); // an engine call may destroy or detach
            if (c->r.state != CTX_RUNNING)
                return VM_OPS_PER_SLICE - left; // halted from outside (cannot happen today)
            if (SYS_RESULT(fn))
                st[sp++] = result; // room: an argument was popped, or checked above
            break;
        }

        case VM_OP_BRK:
#ifdef SERVAL_LINK_AGENT
            // debug link: with a debugger attached the game parks here (the
            // registers saved); a breakpoint the agent patched gives back the
            // opcode it replaced, run in BRK's place (displaced execution:
            // one op counted), and a script's own BRK goes on after itself.
            // With no debugger the agent logs, as below.
            op = link_brk(c, at, sp, fp);
            forget_checked(); // a debugger may change anything while parked
            code = blob;      // a copy made while parked runs at once
            size = blob_size;
            if (op != VM_OP_BRK)
                goto dispatch;
#elif defined(SERVAL_DEBUG)
            debug_log(text_format("vm: BRK at 0x%x", at));
#endif
            break;
        case VM_OP_TRACE: {
            OPERAND(2);
#ifdef SERVAL_DEBUG
            u32 index = le16(code + pc);
            const char* s = index < string_count ? string_of(index) : "?";
            if (sp > base)
                debug_log(text_format("vm: %s %d", s, (int)st[sp - 1]));
            else
                debug_log(text_format("vm: %s", s));
#endif
            pc += 2;
            break;
        }

        default:
            WARN_ONCE(WARN_UNKNOWN_OP, "vm: unknown opcode 0x%x at 0x%x; halted", op, at);
            LINK_FAULT(OPCODE, WARN_UNKNOWN_OP); // debug link
            goto ended;
        }
    }

#undef OPERAND
#undef NEED
#undef ROOM
#undef BINARY

escaped:
    WARN_ONCE(WARN_ESCAPED,
              "vm: a script ran out of the blob at 0x%x (%u bytes): a bad jump or call, or a "
              "handler without HALT at its end; halted",
              at, size);
    LINK_FAULT(ESCAPED, WARN_ESCAPED); // debug link: FAULT, and stop on fault, before the halt
    goto ended;
overflow:
    WARN_ONCE(WARN_OVERFLOW, "vm: stack overflow at 0x%x (more than %d cells); halted", at,
              VM_STACK);
    LINK_FAULT(STACK, WARN_OVERFLOW); // debug link
    goto ended;
underflow:
    WARN_ONCE(WARN_UNDERFLOW, "vm: stack underflow at 0x%x (opcode 0x%x needs more cells); halted",
              at, (u32)code[at]);
    LINK_FAULT(STACK, WARN_UNDERFLOW); // debug link
    goto ended;
call_depth:
    WARN_ONCE(WARN_CALL_DEPTH, "vm: CALL at 0x%x is nested more than %d deep; halted", at,
              VM_CALLS);
    LINK_FAULT(CALLS, WARN_CALL_DEPTH); // debug link
    goto ended;
reaction_wait:
#ifdef SERVAL_DEBUG
    WARN_ONCE(WARN_REACTION_WAIT,
              "vm: a %s reaction waits at 0x%x; only Create and Room Start may wait, so it is "
              "halted",
              event_names[c->r.event], at);
#endif
    LINK_FAULT(WAIT, WARN_REACTION_WAIT); // debug link
    goto ended;
budget: // the op at `at` is not run
#ifdef SERVAL_DEBUG
    if (first_warning(reaction ? WARN_REACTION_BUDGET : WARN_BUDGET))
        SERVAL_WARN("vm: a %s %s ran %d ops in one phase (an endless loop?); it %s at 0x%x",
                    event_names[c->r.event], reaction ? "reaction" : "behaviour", VM_OPS_PER_SLICE,
                    reaction ? "is halted (reactions can't wait)" : "waits a frame", at);
#endif
    LINK_FAULT(BUDGET, reaction ? WARN_REACTION_BUDGET : WARN_BUDGET); // debug link
    if (reaction)
        goto ended;
    c->r.wait_frames = 1;
    c->r.state = CTX_WAIT_FRAMES;
    goto suspend;
suspend:
    c->r.pc = pc;
    c->r.sp = (u8)sp;
    c->r.fp = (u8)fp;
    return VM_OPS_PER_SLICE - left;
ended:
    finish(c);
    return VM_OPS_PER_SLICE - left;
}

// The interpreter. On the GBA there are two: the one every ROM has, every op
// in its own loop as Thumb code in ROM, and the one with the fast ops, which
// only a ROM made with VM_IWRAM links (vm_internal.h) and which run() then
// uses. Elsewhere there is one, with the fast ops.
#ifdef SERVAL_GBA
__attribute__((flatten)) static u32 execute(Context* c, bool reaction) {
    return interpret(c, reaction, false);
}

u32 serval_vm_execute_fast(Context* c, bool reaction) {
    return interpret(c, reaction, true);
}
#else
static u32 execute(Context* c, bool reaction) {
    return interpret(c, reaction, true);
}
#endif

static void run(Context* c, bool reaction) {
#ifdef SERVAL_GBA
    ops_frame += &serval_vm_execute ? serval_vm_execute(c, reaction) : execute(c, reaction);
#else
    ops_frame += execute(c, reaction);
#endif
    LINK_RAN(reaction); // debug link: a stepped context that ended meanwhile parks now
}

// --- Scheduler ---------------------------------------------------------------

// The return points of a behaviour that waits inside a CALL, while a reaction
// runs on top of it: the reaction's own calls start at depth 0, in the same
// slots. One set is enough, as for `below`: reactions don't nest.
SERVAL_EWRAM_BSS static u32 below_call_pc[VM_CALLS];
SERVAL_EWRAM_BSS static u8 below_call_fp[VM_CALLS];

// Runs a reaction of slot's attached entity to completion: on top of its
// behaviour if one waits (it always does, if it has one: no script runs while
// events are dispatched), else in a context of its own, freed when it ends.
static void react(u32 slot, u32 handler, Entity other, u32 event) {
    u32 live = bound_context[slot];
    if (!live) {
        Context* c = start_context(handler, bound[slot], other, event, CTX_RUNNING);
        if (c)
            run(c, true);
        LINK_SETTLE(); // debug link: a stepped reaction that ended parks here
        return;
    }
    Context* c = &contexts[live - 1];
    u32 depth = c->r.cp;
    for (u32 k = 0; k < depth; k++) {
        below_call_pc[k] = c->call_pc[k];
        below_call_fp[k] = c->call_fp[k];
    }
    c->below = c->r;
    c->stacked = true;
    start_registers(&c->r, handler, other, CTX_RUNNING, event, c->r.sp);
    run(c, true);
    if (c->r.state < CTX_WAIT_FRAMES) {
        LINK_SETTLE(); // debug link
        return;        // the behaviour was halted meanwhile (cannot happen today)
    }
    for (u32 k = 0; k < depth; k++) {
        c->call_pc[k] = below_call_pc[k];
        c->call_fp[k] = below_call_fp[k];
    }
    LINK_SETTLE(); // debug link: with the behaviour whole again
}

// Slots whose entity destroy() destroyed since the collision pass listed the
// current pair's sets, as bits: the pass skips them even if a spawn has
// reused the slot meanwhile (that entity isn't the one it listed). destroy()
// is the only way an entity dies while the VM runs: no SYS call destroys.
SERVAL_EWRAM_BSS static u32 destroyed_slots[MAX_ENT / 32];

// The Destroy logic (KILL, vm_kill): runs e's Destroy reaction if it is
// attached (on top of its behaviour if that waits), then halts the behaviour,
// unbinds e and destroys it.
static void destroy(Entity e) {
    if (!serval_entity_alive(e))
        return;
    u32 slot = entity_index(e);
    if (attached(slot)) {
        u32 handler = handler_of(bound_object[slot], VM_EV_DESTROY);
        if (handler)
            react(slot, handler, ENTITY_NONE, VM_EV_DESTROY);
        unbind(slot); // halts the behaviour
    }
    entity_destroy(e);
    destroyed_slots[slot / 32] |= 1u << (slot % 32);
}

// Runs a queued event's handler for e (any event but Destroy): a behaviour
// replaces e's live one, a reaction runs to completion.
static void dispatch(Entity e, Entity other, u32 event) {
    if (!serval_entity_alive(e))
        return;
    u32 slot = entity_index(e);
    if (!attached(slot))
        return;
    // Drained, whether it runs, has no handler or is dropped below: the
    // entity's Step reaction may run from now on.
    if (event == VM_EV_CREATE)
        bound_flags[slot] &= (u8)~BIND_CREATE_PENDING;
    u32 handler = handler_of(bound_object[slot], event);
    if (!handler)
        return;
    if (!(BEHAVIOUR_EVENTS & 1u << event)) {
        react(slot, handler, other, event);
        return;
    }
    if (bound_context[slot])
        halt(&contexts[bound_context[slot] - 1]); // at most one behaviour per instance
    Context* c = start_context(handler, e, other, event, CTX_RUNNING);
    if (c)
        run(c, false);
}

// Runs queued events, oldest first, until the queue is empty (including
// events queued meanwhile).
static void drain(void) {
    while (queue_count) {
        QueuedEvent q = queue[queue_head];
        queue_head = (queue_head + 1) % VM_EVENT_QUEUE;
        queue_count--;
        if (q.event == VM_EV_CREATE && entity_index(q.e) < MAX_ENT)
            creates_queued[entity_index(q.e)]--;
        if (q.event == VM_EV_DESTROY)
            destroy(q.e);
        else
            dispatch(q.e, q.other, q.event);
    }
}

// Queues Animation End for each attached entity whose object has a handler
// for it and whose animation finished since the previous check (an edge, so
// an animation the game restarts can raise it again).
static void queue_anim_ends(void) {
    // Only the slots whose object has the handler: most objects have none.
    for (u32 slot = next_bit(anim_end_slots, MAX_ENT, 0); slot < MAX_ENT;
         slot = next_bit(anim_end_slots, MAX_ENT, slot + 1)) {
        if (!attached(slot))
            continue;
        u32 flags = bound_flags[slot];
        if (anim_finished(bound[slot])) {
            if (!(flags & BIND_ANIM_DONE))
                enqueue(bound[slot], ENTITY_NONE, VM_EV_ANIM_END);
            flags |= BIND_ANIM_DONE;
        } else {
            flags &= ~(u32)BIND_ANIM_DONE;
        }
        bound_flags[slot] = (u8)flags;
    }
}

// True (warning) if a phase, or vm_kill's Destroy logic, is running: a phase
// started from inside one (by C code a script reached) would dispatch events
// to a context whose script is running.
static bool nested_phase(const char* who) {
    (void)who; // only for warnings
    if (!in_phase)
        return false;
    WARN_ONCE(WARN_NESTED_PHASE, "%s: called during vm_step, vm_events or vm_kill; ignored", who);
    return true;
}

void vm_step(void) {
    if (nested_phase("vm_step"))
        return;
    LINK_PHASE(true); // debug link: STATS' vm_cycles
    ops_frame = 0;
    in_phase = true;
    // Resume pass: each context in use once, in pool order.
    for (u32 k = next_bit(live_contexts, VM_CONTEXTS, 0); k < VM_CONTEXTS;
         k = next_bit(live_contexts, VM_CONTEXTS, k + 1)) {
        Context* c = &contexts[k];
        if (c->self != ENTITY_NONE && !serval_entity_alive(c->self)) {
            u32 slot = entity_index(c->self);
            if (slot < MAX_ENT && bound[slot] == c->self)
                attached(slot); // a stale binding: warns, halts its context
            halt(c);
            continue;
        }
        bool resume;
        switch (c->r.state) {
        case CTX_READY:
            resume = true;
            break;
        case CTX_WAIT_FRAMES:
            resume = --c->r.wait_frames == 0;
            break;
        case CTX_WAIT_ANIM:
            // The game may have switched self to a sprite without a one-shot
            // animation since: then nothing would end the wait.
            if (anim_waitable(c->self)) {
                resume = anim_finished(c->self);
            } else {
                WARN_ONCE(WARN_WAIT_ANIM,
                          "vm: WAIT_ANIM at 0x%x: self no longer has a one-shot animation to "
                          "wait for (its sprite or components changed); not waiting",
                          c->r.pc - 1);
                resume = true;
            }
            break;
        case CTX_WAIT_MOVE:
            // path_active(c->self), whose aliveness is known (above).
            resume = !ent_has(entity_index(c->self), C_PATH);
            break;
        default:
            resume = false;
            break;
        }
        if (resume)
            run(c, false);
    }
    queue_anim_ends();
    drain(); // Creates queued since the last phase run before their first Step
    // Step reactions, in entity order, for attached entities whose Create has
    // been drained: on top of their behaviour if it waits. Every bound slot is
    // looked at, the Step handler or not, so that a stale binding is found
    // (and warned about) here, as it always was.
    for (u32 slot = next_bit(bound_slots, MAX_ENT, 0); slot < MAX_ENT;
         slot = next_bit(bound_slots, MAX_ENT, slot + 1)) {
        if (!attached(slot) || (bound_flags[slot] & (BIND_CREATE_PENDING | BIND_STEP)) != BIND_STEP)
            continue;
        react(slot, handler_of(bound_object[slot], VM_EV_STEP), ENTITY_NONE, VM_EV_STEP);
    }
    drain(); // events the Step reactions queued, e.g. the Create of an entity they spawned
    in_phase = false;
    LINK_PHASE(false); // debug link
}

// --- Collisions --------------------------------------------------------------

// vm_collide's pairs, in the order they were set: component masks, never 0.
SERVAL_EWRAM_BSS static u32 collide_a[VM_COLLIDE_PAIRS], collide_b[VM_COLLIDE_PAIRS];
static u32 collide_count;
// The pass's lists of the current pair's sets (slot indices, ascending), and
// the slots listed in both, as bits.
SERVAL_EWRAM_BSS static u8 set_a[MAX_ENT], set_b[MAX_ENT];
SERVAL_EWRAM_BSS static u32 in_both[MAX_ENT / 32];

static bool slot_bit(const u32* bits, u32 slot) {
    return bits[slot / 32] >> (slot % 32) & 1;
}

// Marks the slots both sorted lists hold in in_both; true if there are any.
static bool mark_both(const u8* a, u32 na, const u8* b, u32 nb) {
    for (u32 k = 0; k < MAX_ENT / 32; k++)
        in_both[k] = 0;
    bool any = false;
    for (u32 j = 0, k = 0; j < na && k < nb;) {
        if (a[j] < b[k]) {
            j++;
        } else if (a[j] > b[k]) {
            k++;
        } else {
            in_both[a[j] / 32] |= 1u << (a[j] % 32);
            any = true;
            j++;
            k++;
        }
    }
    return any;
}

// True if listed slot i is still in its set: alive, with the set's
// components (a reaction may have changed its tags), and not destroyed since
// the pair's sets were listed (the slot may hold a newer entity).
static bool still_in_set(u32 i, u32 mask) {
    return ent_has(i, mask) && !slot_bit(destroyed_slots, i);
}

// Queues a Collision event for slot i's entity, with slot o's as OTHER, if it
// is attached to an object with a Collision handler.
static void collision(u32 i, u32 o) {
    if (attached(i) && handler_of(bound_object[i], VM_EV_COLLISION))
        enqueue(bound[i], entity_at(o), VM_EV_COLLISION);
}

// Tests one pair: every listed entity of set a against every one of set b,
// in slot order, running the Collision reactions of each overlap before the
// next test (vm.h, vm_collide). The queue is empty at each overlap (drained
// before the pass and after each overlap), so its two events always fit.
static void collide_pair(u32 ma, u32 mb) {
    for (u32 k = 0; k < MAX_ENT / 32; k++)
        destroyed_slots[k] = 0;
    u32 na = ecs_gather(ma, set_a);
    if (!na)
        return;
    const u8* list_b = set_a; // the same set: listed once
    u32 nb = na;
    if (mb != ma) {
        nb = ecs_gather(mb, set_b);
        list_b = set_b;
    }
    // Entities in both sets meet twice, as (x, y) and (y, x): only the first,
    // with the lower slot as a, is tested. With the same set, that is every
    // pair after the entity in the list.
    bool shared = ma != mb && mark_both(set_a, na, list_b, nb);
    for (u32 j = 0; j < na; j++) {
        u32 x = set_a[j];
        if (!still_in_set(x, ma))
            continue;
        for (u32 k = ma == mb ? j + 1 : 0; k < nb; k++) {
            u32 y = list_b[k];
            // The overlap first: it is the common reason to go on, and the
            // only cost most tests have. The rest is checked on a hit.
            if (!body_overlap(x, y) || y == x || !still_in_set(y, mb))
                continue;
            if (shared && y < x && slot_bit(in_both, x) && slot_bit(in_both, y))
                continue; // tested as (y, x)
            collision(x, y);
            collision(y, x);
            drain();
            if (!still_in_set(x, ma))
                break; // a reaction killed x or took it out of the set
        }
    }
}

bool vm_collide(u32 a, u32 b) {
    if (!a || !b) {
        WARN_ONCE(WARN_COLLIDE_MASK,
                  "vm_collide: a mask of 0 would test every live entity (C_BODY means every "
                  "body); not set");
        return false;
    }
    for (u32 p = 0; p < collide_count; p++) {
        if ((collide_a[p] == a && collide_b[p] == b) || (collide_a[p] == b && collide_b[p] == a))
            return true; // set already: setting it again would raise its events twice
    }
    if (collide_count == VM_COLLIDE_PAIRS) {
        WARN_ONCE(WARN_COLLIDE_FULL,
                  "vm_collide: %d pairs are set already (VM_COLLIDE_PAIRS); not set "
                  "(vm_collide_clear removes them)",
                  VM_COLLIDE_PAIRS);
        return false;
    }
    collide_a[collide_count] = a;
    collide_b[collide_count] = b;
    collide_count++;
    return true;
}

void vm_collide_clear(void) {
    collide_count = 0;
}

void vm_events(void) {
    if (nested_phase("vm_events"))
        return;
    LINK_PHASE(true); // debug link: STATS' vm_cycles
    in_phase = true;
    drain(); // what game code queued since vm_step
    // No blob, no attached entity: nothing could react to a collision (and
    // with nothing bound, testing the pairs would do nothing at all).
    if (blob && next_bit(bound_slots, MAX_ENT, 0) < MAX_ENT) {
        for (u32 p = 0; p < collide_count; p++)
            collide_pair(collide_a[p], collide_b[p]);
    }
    in_phase = false;
    LINK_PHASE(false); // debug link
}

// --- Entities and events -----------------------------------------------------

void vm_attach(Entity e, u16 object) {
    if (!blob) {
        WARN_ONCE(WARN_ATTACH_BLOB, "vm_attach: no scripts are loaded (vm_load); ignored");
        return;
    }
    if (object >= object_count) {
        WARN_ONCE(WARN_ATTACH_OBJECT, "vm_attach: no object %u (the blob has %u); ignored",
                  (u32)object, object_count);
        return;
    }
    if (!serval_entity_alive(e)) {
        WARN_ONCE(WARN_ATTACH_ENTITY,
                  "vm_attach: entity %u is not alive (stale handle or ENTITY_NONE); ignored",
                  (u32)e);
        return;
    }
    bind(e, object);
}

void vm_detach(Entity e) {
    u32 slot = entity_index(e);
    if (e != ENTITY_NONE && slot < MAX_ENT && bound[slot] == e && attached(slot))
        unbind(slot);
}

void vm_kill(Entity e) {
    if (e == ENTITY_NONE) { // as KILL: misuse; a dead entity is just skipped
        WARN_ONCE(WARN_VM_KILL_NONE, "vm_kill: ENTITY_NONE; ignored");
        return;
    }
    if (in_phase) {
        enqueue(e, ENTITY_NONE, VM_EV_DESTROY);
        return;
    }
    // The Destroy reaction runs now; while it does, this counts as a phase
    // (loads are refused, vm_kill queues, vm_step and vm_events don't nest).
    in_phase = true;
    destroy(e);
    in_phase = false;
}

int vm_start(u16 object, u8 event) {
    if (!blob) {
        WARN_ONCE(WARN_START_BLOB, "vm_start: no scripts are loaded (vm_load); returns -1");
        return -1;
    }
    if (object >= object_count) {
        WARN_ONCE(WARN_START_OBJECT, "vm_start: no object %u (the blob has %u); returns -1",
                  (u32)object, object_count);
        return -1;
    }
    u32 handler = event < VM_EV_COUNT ? handler_of(object, event) : 0;
    if (!handler) {
        WARN_ONCE(WARN_START_HANDLER, "vm_start: object %u has no handler for event %u; returns -1",
                  (u32)object, (u32)event);
        return -1;
    }
    Context* c = start_context(handler, ENTITY_NONE, ENTITY_NONE, event, CTX_READY);
    LINK_THREAD(c, object); // debug link: what a hot reload restarts it from
    return c ? (int)context_index(c) : -1;
}

void vm_event(Entity e, Entity other, u8 event) {
    if (event >= VM_EV_COUNT) {
        WARN_ONCE(WARN_EVENT, "vm_event: no event %u (VM_EV_CREATE to VM_EV_ROOM_START); ignored",
                  (u32)event);
        return;
    }
    // Destroy is exactly KILL: queued, `other` unused (the reaction's OTHER is
    // 0), and no entity at all warns.
    if (event == VM_EV_DESTROY && e == ENTITY_NONE) {
        WARN_ONCE(WARN_EVENT_DESTROY_NONE, "vm_event: Destroy for ENTITY_NONE; ignored");
        return;
    }
    enqueue(e, other, event);
}

// --- Loading -----------------------------------------------------------------

// Checks the header and tables; warns about the first problem found.
static bool valid_blob(const u8* b, u32 size, const char* who) {
    (void)who; // only for warnings
    if (!serval_plausible_pointer(b) || size < VM_HEADER_SIZE) {
        SERVAL_WARN("%s: the blob is %s; nothing is loaded", who,
                    !serval_plausible_pointer(b) ? "not a valid pointer"
                                                 : "shorter than its 16-byte header");
        return false;
    }
    if (b[0] != 'S' || b[1] != 'V' || b[2] != 'M' || b[3] != 'B') {
        SERVAL_WARN("%s: not a script blob (no \"SVMB\" at its start); nothing is loaded", who);
        return false;
    }
    if (b[4] != VM_FORMAT_VERSION) {
        SERVAL_WARN("%s: the blob is format version %u, but this engine runs version %d; nothing "
                    "is loaded",
                    who, (u32)b[4], VM_FORMAT_VERSION);
        return false;
    }
    if (b[5] != VM_CELL_BYTES) {
        SERVAL_WARN("%s: the blob has %u-byte cells, but this engine's are %d bytes; nothing is "
                    "loaded",
                    who, (u32)b[5], VM_CELL_BYTES);
        return false;
    }
    u32 flags = le16(b + 6);
    if (flags & ~(u32)VM_FLAG_GLOBAL_VALUES) {
        SERVAL_WARN("%s: the blob's header flags are 0x%x, but this engine knows only bit 0 "
                    "(the globals' initial values; the others must be 0); nothing is loaded",
                    who, flags);
        return false;
    }
    u32 objects = le16(b + 8), strings = le16(b + 10), used_globals = le16(b + 12);
    u32 arrays = le16(b + 14);
    if (used_globals > VM_GLOBALS) {
        SERVAL_WARN("%s: the blob uses %u globals; the most is %d; nothing is loaded", who,
                    used_globals, VM_GLOBALS);
        return false;
    }
    u32 arrays_at = VM_HEADER_SIZE + objects * VM_OBJECT_SIZE + strings * 4;
    // The globals' initial values, if the flag says they are there, end the tables.
    u32 values = flags & VM_FLAG_GLOBAL_VALUES ? used_globals * VM_CELL_BYTES : 0;
    u32 tables_end = arrays_at + arrays * VM_ARRAY_RECORD_SIZE + values;
    if (tables_end > size) {
        SERVAL_WARN("%s: the blob's tables (%u objects, %u strings, %u arrays%s) need %u bytes, "
                    "but it has %u; nothing is loaded",
                    who, objects, strings, arrays, values ? ", the globals' initial values" : "",
                    tables_end, size);
        return false;
    }
    for (u32 object = 0; object < objects; object++) {
        const u8* record = b + VM_HEADER_SIZE + object * VM_OBJECT_SIZE;
        if (le16(record + 6)) {
            SERVAL_WARN("%s: object %u's reserved field is not 0; nothing is loaded", who, object);
            return false;
        }
        for (u32 event = 0; event < VM_EV_COUNT; event++) {
            u32 offset = le32(record + 8 + event * 4);
            if (offset && (offset < tables_end || offset >= size)) {
                SERVAL_WARN("%s: object %u's handler %u is at 0x%x, outside the code (0x%x to "
                            "0x%x); nothing is loaded",
                            who, object, event, offset, tables_end, size);
                return false;
            }
        }
    }
    for (u32 n = 0; n < arrays; n++) {
        const u8* record = b + arrays_at + n * VM_ARRAY_RECORD_SIZE;
        u32 length = le16(record), kind = record[2], where = le32(record + 4);
        if (kind >= VM_ARRAY_KIND_COUNT || record[3]) {
            SERVAL_WARN("%s: array %u has kind %u and reserved byte %u (kinds: 0 RAM, 1 s8, 2 u8, "
                        "3 s16, 4 u16, 5 s32; the reserved byte must be 0); nothing is loaded",
                        who, n, kind, (u32)record[3]);
            return false;
        }
        if (kind == VM_ARRAY_RAM ? where > VM_ARRAY_CELLS || length > VM_ARRAY_CELLS - where
                                 : where < tables_end || where > size ||
                                       length * element_size[kind] > size - where) {
            SERVAL_WARN("%s: array %u (%u elements at %u) is outside %s; nothing is loaded", who, n,
                        length, where,
                        kind == VM_ARRAY_RAM ? "the RAM arrays' pool (VM_ARRAY_CELLS cells)"
                                             : "the blob's data past its tables");
            return false;
        }
    }
    const u8* string_table = b + VM_HEADER_SIZE + objects * VM_OBJECT_SIZE;
    // A string ends inside the blob if it starts before `ended`, just past the
    // blob's last NUL (tables_end if it has none past the tables).
    u32 ended = size;
    while (strings && ended > tables_end && b[ended - 1] != 0)
        ended--;
    for (u32 index = 0; index < strings; index++) {
        u32 offset = le32(string_table + index * 4);
        if (offset < tables_end || offset >= size) {
            SERVAL_WARN("%s: string %u is at 0x%x, outside the blob's data (0x%x to 0x%x); "
                        "nothing is loaded",
                        who, index, offset, tables_end, size);
            return false;
        }
        if (offset >= ended) {
            SERVAL_WARN("%s: string %u (at 0x%x) has no NUL before the end of the blob; nothing "
                        "is loaded",
                        who, index, offset);
            return false;
        }
    }
    return true;
}

// A fingerprint of a valid blob's RAM array layout (the array count, each
// array's kind, and each RAM array's length and first cell): vm_reload keeps
// the pool's cells when it is unchanged. Kept as a number, not read back from
// the old blob, which a hot reload may already have overwritten.
static u32 layout_of(const u8* b) {
    u32 arrays = le16(b + 14);
    const u8* table = b + VM_HEADER_SIZE + le16(b + 8) * VM_OBJECT_SIZE + le16(b + 10) * 4;
    u32 hash = 2166136261u; // FNV-1a, over the fields' bytes
#define MIX(byte) hash = (hash ^ (u8)(byte)) * 16777619u
    MIX(arrays);
    MIX(arrays >> 8);
    for (u32 n = 0; n < arrays; n++) {
        const u8* record = table + n * VM_ARRAY_RECORD_SIZE;
        MIX(record[2]); // the kind; a RAM array's whole record (length, first cell)
        for (u32 k = 0; record[2] == VM_ARRAY_RAM && k < VM_ARRAY_RECORD_SIZE; k++)
            MIX(record[k]);
    }
#undef MIX
    return hash;
}

// Makes b (NULL: none) the loaded blob: halts every context, empties the
// queue and detaches every entity, except, when hot reloading (keep), those
// attached to objects b still has, which keep their instance fields. Leaves
// the globals and the RAM arrays alone.
static void install(const u8* b, u32 size, bool keep) {
    u32 objects = b ? le16(b + 8) : 0;
    for (u32 k = 0; k < VM_CONTEXTS; k++) {
        contexts[k].r.state = CTX_FREE;
        contexts[k].stacked = false;
    }
    for (u32 w = 0; w < BIT_WORDS(VM_CONTEXTS); w++)
        live_contexts[w] = 0;
    queue_head = queue_count = 0;
    for (u32 slot = 0; slot < MAX_ENT; slot++) {
        creates_queued[slot] = 0;
        bound_context[slot] = 0;
        // A binding kept by a hot reload lost its queued Create with the queue:
        // its Step reaction must not wait for it.
        bound_flags[slot] &= (u8)~BIND_CREATE_PENDING;
        if (!(keep && attached(slot) && bound_object[slot] < objects)) {
            bound[slot] = ENTITY_NONE;
            clear_fields(slot);
        }
    }
    reset_warnings();
    blob = b;
    blob_size = b ? size : 0;
    object_count = objects;
    string_count = b ? le16(b + 10) : 0;
    global_count = b ? le16(b + 12) : 0;
    array_count = b ? le16(b + 14) : 0;
    array_table = VM_HEADER_SIZE + object_count * VM_OBJECT_SIZE + string_count * 4;
    // A kept binding's object may have other handlers now.
    for (u32 w = 0; w < BIT_WORDS(MAX_ENT); w++)
        bound_slots[w] = anim_end_slots[w] = 0;
    for (u32 slot = 0; slot < MAX_ENT; slot++) {
        bound_flags[slot] &= (u8)~BIND_STEP;
        if (bound[slot] != ENTITY_NONE)
            note_binding(slot);
    }
    LINK_LOADED(); // debug link: LOADED; every breakpoint site is gone
}

// True (warning) if a phase (or vm_kill's Destroy logic) is running: vm_load,
// vm_reload and vm_unload would pull the blob, contexts and queue from under
// the running script. Scripts can't call them in v1 (no SYS call leads there),
// so only game C code run from inside vm_step, vm_events or vm_kill could; it
// is refused.
static bool loading_in_phase(const char* who) {
    (void)who; // only for warnings
    if (!in_phase)
        return false;
    WARN_ONCE(WARN_LOAD_IN_PHASE,
              "%s: called during vm_step, vm_events or vm_kill; ignored (load between frames)",
              who);
    return true;
}

// vm_load and vm_reload (keep: hot reload). An invalid blob unloads.
static bool load(const u8* b, u32 size, bool keep, const char* who) {
    if (loading_in_phase(who))
        return false;
    if (!valid_blob(b, size, who)) {
        install(NULL, 0, false);
        return false;
    }
    u32 used_globals = le16(b + 12);
    if (!(keep && blob && used_globals == global_count)) {
        if (keep && blob)
            SERVAL_WARN("%s: the new blob uses %u globals, the old one %u; globals start again "
                        "(at their initial values, else 0)",
                        who, used_globals, global_count);
        // The initial values follow the array table (valid_blob checked
        // they are inside the blob).
        const u8* values = b + VM_HEADER_SIZE + le16(b + 8) * VM_OBJECT_SIZE + le16(b + 10) * 4 +
                           le16(b + 14) * VM_ARRAY_RECORD_SIZE;
        bool initial = le16(b + 6) & VM_FLAG_GLOBAL_VALUES;
        for (u32 k = 0; k < VM_GLOBALS; k++)
            globals[k] = initial && k < used_globals ? (s32)le32(values + k * VM_CELL_BYTES) : 0;
    }
    u32 layout = layout_of(b);
    if (!(keep && blob && layout == ram_layout)) {
        if (keep && blob)
            SERVAL_WARN("%s: the new blob's RAM arrays are laid out differently; their cells are "
                        "zeroed",
                        who);
        for (u32 k = 0; k < VM_ARRAY_CELLS; k++)
            array_cells[k] = 0;
    }
    install(b, size, keep);
    ram_layout = layout;
    return true;
}

bool vm_load(const u8* b, u32 size) {
    return load(b, size, false, "vm_load");
}

bool vm_reload(const u8* b, u32 size) {
    return load(b, size, true, "vm_reload");
}

void vm_unload(void) {
    if (!loading_in_phase("vm_unload"))
        install(NULL, 0, false);
}

void vm_bind(const VmBindings* b) {
    if (b) {
        bindings = *b;
    } else {
        bindings = (VmBindings){0};
    }
}

// --- Inspecting --------------------------------------------------------------

s32 vm_global(u16 index) {
    if (index >= VM_GLOBALS) {
        WARN_ONCE(WARN_GLOBAL, "vm_global: no global %u (0 to %d); returns 0", (u32)index,
                  VM_GLOBALS - 1);
        return 0;
    }
    return globals[index];
}

void vm_set_global(u16 index, s32 value) {
    if (index >= VM_GLOBALS) {
        WARN_ONCE(WARN_GLOBAL, "vm_set_global: no global %u (0 to %d); ignored", (u32)index,
                  VM_GLOBALS - 1);
        return;
    }
    globals[index] = value;
}

int vm_object_of(Entity e) {
    u32 slot = entity_index(e);
    if (e == ENTITY_NONE || slot >= MAX_ENT || bound[slot] != e || !attached(slot))
        return -1;
    return bound_object[slot];
}

// The host's GETP and SETP: the ops' checks and conversions (prop_slot,
// get_prop, set_prop), warning as the call.
s32 vm_prop(Entity e, u32 prop) {
    int i = prop_slot(prop, e, (s32)e, (PropUser){"vm_prop", 0});
    return prop_read(i, prop);
}

void vm_set_prop(Entity e, u32 prop, s32 value) {
    PropUser user = {"vm_set_prop", 0};
    if (read_only_refused(prop, user))
        return;
    int i = prop_slot(prop, e, (s32)e, user);
    if (i >= 0)
        set_prop((u32)i, prop, value);
}

int serval_vm_attached_object(Entity e) {
    u32 slot = entity_index(e);
    if (e == ENTITY_NONE || slot >= MAX_ENT || bound[slot] != e || !serval_entity_alive(e))
        return -1;
    return bound_object[slot];
}

s32 serval_vm_field(Entity e, u32 n) {
    if (n >= VM_FIELDS || serval_vm_attached_object(e) < 0)
        return 0;
    return fields[entity_index(e)][n];
}

s32 serval_vm_array_cell(u32 n) {
    return n < VM_ARRAY_CELLS ? array_cells[n] : 0;
}

// vm fixed cost: what the scheduler's passes visit (live_contexts,
// bound_slots, anim_end_slots, BIND_STEP) against what it summarizes: the
// contexts' states, the bindings and their objects' handlers.
bool serval_vm_bookkeeping_ok(void) {
    for (u32 k = 0; k < VM_CONTEXTS; k++) {
        if ((next_bit(live_contexts, VM_CONTEXTS, k) == k) != (contexts[k].r.state != CTX_FREE))
            return false;
    }
    for (u32 slot = 0; slot < MAX_ENT; slot++) {
        bool is_bound = bound[slot] != ENTITY_NONE;
        if ((next_bit(bound_slots, MAX_ENT, slot) == slot) != is_bound)
            return false;
        bool anim_end = is_bound && handler_of(bound_object[slot], VM_EV_ANIM_END);
        if ((next_bit(anim_end_slots, MAX_ENT, slot) == slot) != anim_end)
            return false;
        if (is_bound &&
            !(bound_flags[slot] & BIND_STEP) != !handler_of(bound_object[slot], VM_EV_STEP))
            return false;
    }
    return true;
}

u32 vm_ops_this_frame(void) {
    return ops_frame;
}

bool vm_idle(void) {
    return !queue_count && next_bit(live_contexts, VM_CONTEXTS, 0) == VM_CONTEXTS;
}

// --- Debug link --------------------------------------------------------------

// debug link: the VM's state for the agent's VM part (src/core/vm_link.c;
// docs/debug-link.md), read and written without warnings or side effects, in
// debug builds with the agent. serval_link_vm is what the agent's core
// (link.c) refers to weakly: defined here, it exists only in games that link
// the VM, and so does the part it points at.
#ifdef SERVAL_LINK_AGENT
#include "link_internal.h"

const ServalLinkVmPart* const serval_link_vm = &serval_link_vm_part;

const u8* serval_vm_link_blob(u32* size) {
    *size = blob_size;
    return blob;
}

u32 serval_vm_link_contexts(void) {
    u32 live = 0;
    for (u32 k = next_bit(live_contexts, VM_CONTEXTS, 0); k < VM_CONTEXTS;
         k = next_bit(live_contexts, VM_CONTEXTS, k + 1))
        live++;
    return live;
}

u32 serval_vm_link_queued(void) {
    return queue_count;
}

int serval_vm_link_context_of(Entity e) {
    if (serval_vm_attached_object(e) < 0)
        return -1;
    u32 live = bound_context[entity_index(e)];
    return live ? (int)live - 1 : -1;
}

void serval_vm_link_set_field(Entity e, u32 n, s32 value) {
    if (n < VM_FIELDS && serval_vm_attached_object(e) >= 0)
        fields[entity_index(e)][n] = value;
}

void serval_vm_link_set_array_cell(u32 n, s32 value) {
    if (n < VM_ARRAY_CELLS)
        array_cells[n] = value;
}

// debug link (E6): the VM's part of breakpoints, stepping, contexts and
// frames, and faults (vm_link.c), and the hooks above (Debug link hooks).

// The fault warnings FAULT has carried since the load (a bit per WARN_*):
// FAULT carries the VM's warning once per kind per loaded blob, as the log has
// it. The most events queued since the agent last asked.
SERVAL_EWRAM_BSS static u32 link_faults;
SERVAL_EWRAM_BSS static u32 link_queue_peak;
SERVAL_EWRAM_BSS static bool link_ended; // the stepped context ended during a run: park after it
_Static_assert(WARN_ESCAPED < 32 && WARN_UNKNOWN_OP < 32 && WARN_OVERFLOW < 32 &&
                   WARN_UNDERFLOW < 32 && WARN_CALL_DEPTH < 32 && WARN_BUDGET < 32 &&
                   WARN_REACTION_BUDGET < 32 && WARN_REACTION_WAIT < 32 && WARN_SYS < 32,
               "link_faults has a bit for each fault's warning");

void serval_vm_link_use_copy(const u8* copy) {
    blob = copy; // byte for byte the blob: blob_size, the tables' offsets and every pc hold
}

u32 serval_vm_link_queue_peak(void) {
    u32 peak = link_queue_peak;
    link_queue_peak = 0;
    return peak;
}

bool serval_vm_link_context(u32 k, ServalVmLinkContext* out) {
    if (k >= VM_CONTEXTS || contexts[k].r.state == CTX_FREE)
        return false;
    Context* c = &contexts[k];
    const Registers* r = &c->r;
    u32 slot = entity_index(c->self);
    *out = (ServalVmLinkContext){
        .pc = r->pc,
        .self = c->self,
        .other = r->other,
        .object = c->self != ENTITY_NONE && slot < MAX_ENT && bound[slot] == c->self
                      ? bound_object[slot]
                      : -1,
        .wait = r->state == CTX_WAIT_FRAMES ? r->wait_frames : 0,
        .state = r->state,
        .event = r->event,
        .sp = r->sp,
        .fp = r->fp,
        .base = r->base,
        .cp = r->cp,
        .stacked = c->stacked,
        .stack = c->stack,
        .call_pc = c->call_pc,
        .call_fp = c->call_fp,
    };
    if (c->stacked) {
        const Registers* b = &c->below;
        out->below.pc = b->pc;
        out->below.wait = b->state == CTX_WAIT_FRAMES ? b->wait_frames : 0;
        out->below.state = b->state;
        out->below.event = b->event;
        out->below.sp = b->sp;
        out->below.fp = b->fp;
        out->below.base = b->base;
        out->below.cp = b->cp;
        out->below.call_pc = below_call_pc; // set aside by react() while the reaction runs
        out->below.call_fp = below_call_fp;
    }
    return true;
}

// A BRK in execute(): the registers saved where it is, for FRAMES and
// SET_LOCAL while parked; the agent returns the opcode to run in its place.
__attribute__((noinline)) static u32 link_brk(Context* c, u32 at, u32 sp, u32 fp) {
    c->r.pc = at;
    c->r.sp = (u8)sp;
    c->r.fp = (u8)fp;
    return serval_vm_link_brk(context_index(c), at);
}

// A fault in execute(), its warning just given (or not: once per kind per
// load): the registers saved as they were when it faulted.
__attribute__((noinline)) static void link_fault(Context* c, u32 kind, u32 problem, u32 at, u32 sp,
                                                 u32 fp) {
    c->r.pc = at;
    c->r.sp = (u8)sp;
    c->r.fp = (u8)fp;
    bool fresh = warned[problem] && !(link_faults >> problem & 1u);
    link_faults |= 1u << problem;
    serval_vm_link_fault(context_index(c), kind, at, fresh ? serval_warn_text() : NULL);
}

// The stepped context halted (reaction false) or a reaction on it ended
// (true). It parks at once where nothing is left half done: its own end, or
// a halt outside any script's run. A reaction's end waits for react() to give
// the behaviour beneath its return points back, and a halt during another
// context's run (a stale binding that run found) for that run's end, after
// which its blob is read again.
static void link_halted(Context* c, bool reaction) {
    if (!serval_vm_link_ends(context_index(c), reaction))
        return;
    bool other_running = false;
    for (u32 k = next_bit(live_contexts, VM_CONTEXTS, 0); k < VM_CONTEXTS;
         k = next_bit(live_contexts, VM_CONTEXTS, k + 1))
        other_running |= &contexts[k] != c && contexts[k].r.state == CTX_RUNNING;
    if (reaction || other_running)
        link_ended = true;
    else
        serval_vm_link_ended();
}

static void link_settle(void) {
    link_ended = false;
    serval_vm_link_ended();
}

static void link_queued(u32 count) {
    if (count > link_queue_peak)
        link_queue_peak = count;
}

static void link_loaded(void) {
    link_faults = 0;
    link_ended = false;
    serval_vm_link_loaded();
}

// debug link (E9): hot reload with a plan (docs/debug-link.md#hot-reload),
// beside vm_reload(), which keeps its documented behaviour. The agent's hot
// reload (link_reload.c) takes the new blob and the plan over the link,
// checks them, sets the globals and the RAM arrays itself, and calls
// serval_vm_link_reload() for the rest: the contexts, the bindings and their
// instance fields, and the blob, all at a frame boundary.

// The object each thread (vm_start) runs a handler of: a context with no
// entity has no binding to say so, and a reload restarts it from it.
SERVAL_EWRAM_BSS static u16 link_thread_object[VM_CONTEXTS];

static void link_thread(const Context* c, u32 object) {
    if (c)
        link_thread_object[context_index(c)] = (u16)object;
}

bool serval_vm_link_valid(const u8* b, u32 size) {
    return valid_blob(b, size, "debug link: RELOAD_COMMIT");
}

u32 serval_vm_link_objects(void) {
    return object_count;
}

// Moves a kept context to the new blob: its pc and every return point, each
// in an unchanged function. False, and nothing moved, if one isn't.
static bool relocate_context(Context* c, const ServalVmLinkReload* p) {
    u32 moved[VM_CALLS + 1];
    u32 cp = c->r.cp;
    if (c->stacked || cp > VM_CALLS)
        return false;
    if (!(moved[cp] = p->relocate(p->plan, c->r.pc)))
        return false;
    for (u32 n = 0; n < cp; n++) {
        if (!(moved[n] = p->relocate(p->plan, c->call_pc[n])))
            return false;
    }
    c->r.pc = moved[cp];
    for (u32 n = 0; n < cp; n++)
        c->call_pc[n] = moved[n];
    return true;
}

// Restarts a behaviour from its handler's start in the new blob b: a thread
// in place, ready (the next resume pass runs it); an entity's Create or Room
// Start halted and its event queued, so the next vm_step() drains it (a
// Create without zeroing the instance's fields, unlike vm_attach; its Step
// held until then). False, and nothing changed, if the object (its new
// number) has no handler for the event, the entity is dead, or the queue is
// full: the context is halted then.
static bool restart_context(Context* c, u32 object, const u8* b) {
    u32 event = c->r.event;
    u32 handler = event < VM_EV_COUNT
                      ? le32(b + VM_HEADER_SIZE + object * VM_OBJECT_SIZE + 8 + event * 4)
                      : 0;
    if (!handler)
        return false;
    Entity e = c->self;
    if (e == ENTITY_NONE) {
        start_registers(&c->r, handler, ENTITY_NONE, CTX_READY, event, 0);
        return true;
    }
    if (!serval_entity_alive(e) || queue_count == VM_EVENT_QUEUE)
        return false;
    Entity other = c->r.other;
    halt(c);
    enqueue(e, other, event);
    if (event == VM_EV_CREATE)
        bound_flags[entity_index(e)] |= BIND_CREATE_PENDING;
    return true;
}

void serval_vm_link_reload(const ServalVmLinkReload* p) {
    const u8* b = p->blob;
    for (u32 k = 0; k < VM_CONTEXTS; k++)
        p->outcomes[k] = LINK_RELOAD_NOT_LIVE;
    // The contexts. At a frame boundary every live one is a behaviour, ready
    // or waiting: no reaction runs, none is stacked.
    for (u32 k = next_bit(live_contexts, VM_CONTEXTS, 0); k < VM_CONTEXTS;
         k = next_bit(live_contexts, VM_CONTEXTS, k + 1)) {
        Context* c = &contexts[k];
        u32 action = p->actions[k];
        int object = -1; // its object's new number (-1: gone, or no binding)
        if (c->self == ENTITY_NONE) {
            object = p->object(p->plan, link_thread_object[k]);
        } else {
            u32 slot = entity_index(c->self);
            if (slot < MAX_ENT && bound[slot] == c->self)
                object = p->object(p->plan, bound_object[slot]);
        }
        u32 outcome = LINK_RELOAD_HALTED;
        if (object >= 0 && action != LINK_RELOAD_HALT) {
            bool relocating =
                action == LINK_RELOAD_RELOCATE || action == LINK_RELOAD_RELOCATE_OR_HALT;
            if (relocating && relocate_context(c, p))
                outcome = LINK_RELOAD_KEPT;
            else if (action != LINK_RELOAD_RELOCATE_OR_HALT && restart_context(c, (u32)object, b))
                outcome = LINK_RELOAD_RESTARTED;
        }
        if (outcome == LINK_RELOAD_HALTED)
            halt(c);
        else if (c->self == ENTITY_NONE)
            link_thread_object[k] = (u16)object; // renumbered, for the next reload
        p->outcomes[k] = (u8)outcome;
    }
    // The bindings: renumbered, their instance fields moved; an instance of
    // an object that is gone (or not listed) detached, without Destroy.
    for (u32 slot = next_bit(bound_slots, MAX_ENT, 0); slot < MAX_ENT;
         slot = next_bit(bound_slots, MAX_ENT, slot + 1)) {
        int object = p->object(p->plan, bound_object[slot]);
        if (object < 0) {
            unbind(slot);
            continue;
        }
        bound_object[slot] = (u16)object;
        s32 was[VM_FIELDS];
        for (u32 n = 0; n < VM_FIELDS; n++)
            was[n] = fields[slot][n];
        for (u32 n = 0; n < VM_FIELDS; n++)
            fields[slot][n] = p->field_from[n] < VM_FIELDS ? was[p->field_from[n]] : 0;
    }
    // The blob, and the scheduler's bookkeeping recorded again as install()
    // does (the bindings' objects have other handlers now). The queue is
    // kept, and with it the Create-pending flags; the globals and the RAM
    // arrays are the agent's.
    reset_warnings();
    blob = b;
    blob_size = p->size;
    object_count = le16(b + 8);
    string_count = le16(b + 10);
    global_count = le16(b + 12);
    array_count = le16(b + 14);
    array_table = VM_HEADER_SIZE + object_count * VM_OBJECT_SIZE + string_count * 4;
    ram_layout = layout_of(b);
    for (u32 w = 0; w < BIT_WORDS(MAX_ENT); w++)
        bound_slots[w] = anim_end_slots[w] = 0;
    for (u32 slot = 0; slot < MAX_ENT; slot++) {
        bound_flags[slot] &= (u8)~BIND_STEP;
        if (bound[slot] != ENTITY_NONE)
            note_binding(slot);
    }
    link_faults = 0;
    link_ended = false;
}
#endif // debug link
