/*
 * dos32 - a DOS/4GW-style host for lifted 32-bit DOS-extender programs.
 *
 * Lifted with Lifter(dos=True), an LE program's int, in/out, cli/sti and
 * segment loads call into this host (recomp_types.h, "DOS-extender hooks").
 * It provides what DOS/4GW, DOS and the BIOS gave the program: a flat 32-bit
 * address space with conventional memory and the VGA window in it, DPMI
 * (int 31h), DOS files (int 21h), video (int 10h), keyboard (int 16h, IRQ 1,
 * port 60h), mouse (int 33h) and the timer (PIT, IRQ 0).
 *
 * Nothing here draws or plays: the platform layer (the game's host) reads the
 * screen with dos32_frame, and feeds keys and the mouse in. It runs the guest
 * on a thread of its own; dos32_* calls from other threads are safe.
 *
 * docs: pcrecomp docs/DOS32.md
 */
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Code a program loads from a file at run time (a driver), lifted ahead of
 * time with its offset 0 at vbase. size/bytes are the file's. */
#define DOS32_MAX_MODULES 16
typedef struct { uint32_t vbase, size; const uint8_t* bytes; } dos32_module;

typedef struct {
    const char* root;      /* host folder that is drive C: (UTF-8) */
    const char* cdroot;    /* optional: host folder that is drive D: (a CD, read-only) */
    const char* overlay;   /* optional: a folder laid over root for files opened
                            * read-only (mods); same layout, missing files fall
                            * through to root */
    const char* cwd;       /* DOS current directory, e.g. "\\GAME" */
    const char* progname;  /* DOS path of the program, e.g. "C:\\GAME\\MAIN.EXE" */
    const char* args;      /* command tail, without the program name */
    const uint8_t* image;  /* the relocated LE image (tools/le/le_parse.py) */
    uint32_t image_base, image_size, entry, stack;
    int log;               /* 1: log every int and unknown port to stderr */
    /* optional: the program's dispatch table (sorted by address), for a host
     * that links more than one lifted program; NULL = recomp_dispatch_table */
    const void* dispatch;  /* const recomp_dispatch_entry_t* */
    uint32_t dispatch_count;
    const dos32_module* modules;   /* optional, see dos32_module */
    int module_count;
} dos32_config;

/* Map guest memory, load the image, and run the program to its exit on the
 * calling thread. Returns the program's exit code. A host may call it again
 * afterwards, with the same program or another (DOS ran one, then the next):
 * each run starts on a fresh machine, with the guest clock running on. */
int dos32_run(const dos32_config* cfg);

/* One VESA mode of the host's own size, as mode 0x17F (8-bit, banked or
 * linear, like the standard ones): for a host that has a program draw at a
 * size of its choosing. Up to 4 MB of pixels; 0x0 takes it away again. */
void dos32_vesa_custom(int w, int h);

/* The host file a DOS path names, as the program's own opens find it (the
 * drive letter dropped, relative to the current directory, under root). For
 * host code that reads a program's files: a sound driver's data. */
void dos32_host_path(const char* dos, char* out, size_t n);

/* Guest memory, for the platform layer (game-specific readers, mods). */
uint8_t* dos32_mem(uint32_t va);

/* The screen as 0x00RRGGBB pixels, at most maxw*maxh. Returns 0 while the
 * program is still in a text mode. Safe from any thread (it may tear). */
int dos32_frame(uint32_t* out, int maxw, int maxh, int* w, int* h);
/* The w x h picture of linear mode 13h as palette indices, with the DAC as 0x00RRGGBB colors; 0 in any other mode or
 * size. */
int dos32_frame_indexed(uint8_t* out, int w, int h, uint32_t* pal);
int dos32_video_mode(void);

/* Input from the platform layer. scancode is a set-1 make code; extended
 * keys carry 0xE0 in bits 8-15. Mouse position is in screen pixels. */
void dos32_key(int scancode, int down);
void dos32_mouse(int x, int y, int buttons);
/* The mouse as relative motion (screen pixels, fractions kept): what a game
 * that reads motion and moves the cursor itself (int 33h AX=04h) needs, and
 * what keeps working at the edge of the screen. The host captures the
 * pointer to feed it. dos32_mouse switches back to absolute. */
void dos32_mouse_move(double dx, double dy, int buttons);

/* Pace: the guest thread calls this between frames when it waits on the
 * retrace; the platform layer may set it to throttle or to speed up. */
extern double dos32_speed;        /* 1.0 = the PIT runs at its real rate */
extern volatile int dos32_quit;   /* set to ask the program to stop */
/* Seconds each keyboard poll (int 21h AH=0Bh) takes; 0 (default) = none.
 * Paces a program whose loop runs as fast as the CPU between polls. */
extern double dos32_kbhit_idle;

/* Wait `seconds` of real time on the guest thread, still delivering timer,
 * keyboard and mouse interrupts: how a host paces a program that ran flat
 * out on the CPUs of its day. */
void dos32_idle(double seconds);

/* The DPMI heap (int 31h 0501h), for a host that needs to hold memory back
 * from a program that grabs all it can. 0 if there is none. */
uint32_t dos32_heap_alloc(uint32_t bytes);
void     dos32_heap_free(uint32_t va);

/* Virtual clock: guest time moves only by dos32_advance (and a fixed sliver
 * per read), never by the host's clock. For reproducible headless runs. */
extern int dos32_virtual_clock;
void dos32_advance(double seconds);

/* Save states: the whole machine to a file and back (about 8 MB for a game
 * that grabbed 64 MB, as all-zero pages are left out). Call both on the guest
 * thread, from the same function of a host hook the program calls every frame:
 * lifted code runs on the host's own call stack, so a state only loads where
 * it was saved. `where` names the hook; a load also needs the host's stack
 * depth and the guest's stack pointer to match. Returns 0; -1 for a missing,
 * foreign or unwritable file; -2 for a state saved somewhere else (nothing is
 * changed). */
int dos32_state_save(const char* path, uint32_t where);
int dos32_state_load(const char* path, uint32_t where);

/* CD audio for MSCDEX's play requests. The host gives the disc's tracks as
 * sector counts (track 1 first, the data track; the rest audio, 2352 bytes a
 * sector), and plays what the program asks for: from `offset` sectors into
 * `track` (1-based), `count` sectors; track 0 stops. Called on the guest
 * thread. NULL plays nothing (the program still sees the disc playing). */
void dos32_cd_tracks(int n, const uint32_t* sectors);
extern void (*dos32_cd_play)(int track, uint32_t offset, uint32_t count);

/* Called on the guest thread where interrupts are delivered (interrupts on,
 * none in progress), as often as the timer's: for host work that calls back
 * into the program, as a sound driver's interrupt would. May be NULL. */
extern void (*dos32_on_poll)(void);

/* A device's interrupt request, IRQ n (0-15), from host code on the guest
 * thread (dos32_on_poll): the program's handler runs now. 1 if it ran; 0 if
 * it can't yet (interrupts off, the line masked at the PIC, one in progress);
 * -1 if the program has no handler for it. */
int dos32_irq(int n);

/* Ports an emulated device takes (sb.c): called for every port dos32 does not
 * answer itself; 1 if the port was the device's. May be NULL. */
extern int (*dos32_port_in)(uint32_t port, uint8_t* v);
extern int (*dos32_port_out)(uint32_t port, uint8_t v);

/* A cdecl call into the program, from host code on the guest thread (an
 * override, or dos32_on_poll): `n` dword arguments; returns its eax. The
 * registers are as they were after. */
uint32_t dos32_call(uint32_t va, int n, const uint32_t* args);

/* A call into guest memory that is neither lifted code nor a module: the host
 * may answer it (code the program generates at run time, replaced by a host
 * routine). Receives the target address; returns the routine, or NULL. */
typedef void (*dos32_resolve_fn)(void);
extern dos32_resolve_fn (*dos32_resolve_hook)(uint32_t va);
/* int 21h 4Bh: the program runs another (a DOS path and its command tail,
 * e.g. "C:\COMMAND.COM", "/c intro"). The host runs it and returns its exit
 * code, or -1 for "not found". NULL: every exec fails. */
extern int (*dos32_on_exec)(const char* path, const char* tail);

/* Where the host keeps what a program writes. Every host path int 21h builds under root goes through this before it is
 * used: the host may return the path to use instead (in buf), or NULL for the path as it is. The hook makes any folders
 * and copies it needs; dos32 only calls it. NULL: paths are used as built. */
typedef enum {
    DOS32_PATH_READ,     /* open for reading, stat, attributes */
    DOS32_PATH_WRITE,    /* open an existing file for writing */
    DOS32_PATH_CREATE,   /* create or truncate a file */
    DOS32_PATH_MKDIR,
    DOS32_PATH_DELETE,
    DOS32_PATH_FIND,     /* a directory search: the path ends in a name or a pattern */
    DOS32_PATH_RENAME_FROM
} dos32_path_op;
extern const char* (*dos32_map_path)(const char* path, dos32_path_op op, char* buf, size_t size);

/* How many file operations of the program failed on the host since it started: a create, an open for writing of a file that is
 * there, a read, a write that did not take every byte, a close, a copy. A program that ignores such an answer can be checked by
 * its host. An open for writing (AH=3Dh) of a file that does not exist is not one: a C library asks that before it creates it. */
unsigned dos32_file_errors(void);
/* Called on the guest thread for each of them: what failed, the file's name without its folder, and the errno (ENOSPC for a write
 * that took only a part). May be NULL. */
extern void (*dos32_on_file_error)(const char* operation, const char* name, int error);

/* Files the host serves for reading in place of the ones on disk. open gets every path a read-only open uses (after
 * dos32_map_path) and returns the host's file and its size, or NULL for the file on disk; read returns the bytes read
 * at an offset (-1 on an error). Writes to such a handle fail. NULL: every file comes from the disk. */
typedef struct {
    void* (*open)(const char* path, uint64_t* size);
    long (*read)(void* file, uint64_t offset, void* buf, uint32_t n);
    void (*close)(void* file);
    int (*size)(const char* path, uint64_t* size); /* 1 and the size of a path open serves: what a directory search reports */
    /* The index-th file a directory search of `dir` (host path, trailing separator) lists in addition to the files on disk:
     * its upper-case 8.3 name and size; 0 past the last. NULL: no file is added. */
    int (*list)(const char* dir, unsigned index, char name[16], uint64_t* size);
} dos32_virtual_files;
extern const dos32_virtual_files* dos32_virtual;

/* Called with the fault dos32 treats as fatal, before it reports the fault itself: EXCEPTION_POINTERS on Windows, a
 * dos32_posix_fault elsewhere. A host crash reporter writes its report and ends the process here; if it returns, dos32
 * reports and ends it. */
typedef struct {
    int signal;
    void* info;     /* siginfo_t* */
    void* context;  /* ucontext_t* */
} dos32_posix_fault;
extern void (*dos32_on_fault)(void* exception_pointers);

/* The guest registers and lifted function at a fault, as dos32's own report prints them: for a host's report. */
size_t dos32_describe_context(char* out, size_t size);

void dos32_vga_dump(void);   /* debug: the VGA state on stdout */

/* Called on the guest thread at every retrace the program waits for:
 * frame capture for --record, scripted input. May be NULL. */
extern void (*dos32_on_retrace)(void);

#ifdef __cplusplus
}
#endif
