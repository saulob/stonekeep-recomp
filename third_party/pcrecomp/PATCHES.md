# Local patches

Upstream: https://github.com/sp00nznet/pcrecomp
Commit: `c15bbe6280b61a04baa62157c71962578f8f2827`

The vendored files are upstream except for the following, all kept small and
generic so they can be proposed upstream:

## `runtime/dos32/dos32.c`, `dos32.h`

- `cdroot`: an optional D: drive root, mapped read-only. Stonekeep checks that
  its CD directory cannot be chmod'ed; writes, creates, deletes, renames and
  attribute changes on D: now fail with access denied. Reads and directory
  searches work as before.
- `int 21h 39h` (mkdir), used by Stonekeep for `savegame`.
- `int 10h 1Bh/1Ch` (VGA state size/save/restore acknowledgement), used by
  Stonekeep's VGA probe.
- PIT channel 2 reads (`port 42h`), used by the movie player's frame delay.
- `_AddressOfReturnAddress` is defined for clang/mingw as well as MSVC.
- A POSIX `_mkdir` fallback for the new directory call.

## `runtime/present/present.c`

- `present_title.ini` may be an absolute path, so the game and the launcher can
  share `user\stonekeep.ini` (src/core/paths.h) instead of writing beside the
  executable.

## `runtime/dos32/dos32.c`, `dos32.h` (timer interrupt and run-time code)

- `irq()` restores IF after a guest interrupt handler returns. The lifted
  `iretd` does not reload EFLAGS, so a handler that ran `cli` (Stonekeep's
  HMI tick callback does) left interrupts masked for good and the timer never
  fired again.
- `dos32_resolve_hook`: a call into guest memory that is neither lifted nor a
  module may be answered by the host. Stonekeep uses it for the sprite
  blitter's run-time generated drawing routines.

## `runtime/dos32/dos32.c`, `dos32.h` (where the program's files live, and the fault report)

- `dos32_map_path`: every host path int 21h builds under the root (open, create, mkdir, delete, rename, directory search,
  attributes) goes through this hook, which may answer with the path to use instead. Stonekeep redirects CONFIG and the
  savegame folder to the player's `user` tree (src/core/save_vfs.h) and leaves every original file alone. A rename whose
  source is on one volume and whose destination is on another is a copy and a delete.
- `dos32_virtual`: a read-only open may be answered by the host with a file of its own (an open, read-at-offset and
  close callback, and a size callback that makes FindFirst and FindNext report the served size); its handles read and seek
  like any other and refuse writes. A list callback adds files that exist only on the host to a directory search
  (`*`, `*.*` and 8.3 wildcards; a file on disk of the same name is not listed twice). Stonekeep serves VOICES and GROUP24
  with another language's dialogue text and caption font this way, and the book script, book fonts and sprites as loose
  PATCH files (src/core/text_language.h, src/core/game_text.h), leaving the files untouched.
- `dos32_file_errors`: counts the program's file operations the host could not do whole (a create, an open for writing, a read,
  a short or failed write, a close, a copy), and int 21h 3Eh and the zero-byte write now report a failed close or truncation
  instead of success. An open for writing (3Dh) that finds no file is not counted: Watcom's `fopen("wb")` asks that before every
  create (3Ch), whose own failure is. Stonekeep ignores what fclose returns, so the port checks the counter around a save
  (`src/core/save_guard.cpp`). `dos32_on_file_error` names each counted operation, for the log.
- int 21h 42h (lseek) sign-extends its CX:DX offset. Through a `long` it was right only where that has 32 bits (Windows); on
  64-bit Linux an offset of -1024 from the end went 4 GB past it and the next read gave nothing.
- Host paths are UTF-8 on both platforms; the guest's own names are ASCII and are never converted. On Windows every host
  file call int 21h makes (open, create, delete, mkdir, rename, attributes, directory search, and the state file) goes through
  `host_*` wrappers over the CRT's wide functions (`_wopen`, `_wunlink`, `_wmkdir`, `_wrename`, `_wfindfirst`, `_wfopen`,
  `GetFileAttributesW`), after a checked `MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS)` of at most 1024 UTF-16 units. A
  path that is not valid UTF-8 or does not fit fails with `EINVAL` or `ENAMETOOLONG`, so the int 21h call fails (an empty path
  too, which `dos32_map_path` uses to refuse a change) and the host never falls back to another file. A directory entry's name
  comes back as UTF-8. The process' code page is not changed. On POSIX the `host_*` names are the same calls as before, with
  one `struct host_find` for the directory search in place of the CRT's `_finddata_t` and its shim.
- `dos32_on_fault`: called with a fatal fault before dos32 reports it (EXCEPTION_POINTERS on Windows, a
  `dos32_posix_fault` with the signal, siginfo and ucontext on Linux), so the host's crash reporter
  (src/runtime/crash_guard.c, src/runtime/crash_guard_posix.c) writes the one report; dos32's own report follows only when
  the host returns. `dos32_describe_context` gives the guest registers and the lifted function for that report.
- The Windows vectored fault handler (`on_fault`) acts only on the guest thread. A first-chance fault on another thread
  goes on to that thread's own handlers (graphics and audio drivers, overlays), and the host's unhandled-exception filter
  reports any that none of them takes.

## `runtime/dos32/audio.c`, `audio.h`, `compat.h`

- `audio.c` and `audio.h` are upstream at the pinned commit (themepark-recomp's mixer with
  stream queues and the headless pump), except: the last frame of a stream block interpolates
  into the queued next block instead of holding (a step at every speech and movie block), the
  waveOut feeder runs at time-critical priority, and `audio_underruns()` counts the times the
  device played out every queued block. `compat.h` is a local shim that includes windows.h.
- The `runtime/present` files are no longer built: Stonekeep's presenter is
  `src/runtime/present/`, derived from them.
