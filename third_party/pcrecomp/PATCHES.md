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
  share `%LOCALAPPDATA%\Stonekeep Recompiled\settings.ini` instead of writing
  beside the executable.

## `runtime/dos32/dos32.c`, `dos32.h` (timer interrupt and run-time code)

- `irq()` restores IF after a guest interrupt handler returns. The lifted
  `iretd` does not reload EFLAGS, so a handler that ran `cli` (Stonekeep's
  HMI tick callback does) left interrupts masked for good and the timer never
  fired again.
- `dos32_resolve_hook`: a call into guest memory that is neither lifted nor a
  module may be answered by the host. Stonekeep uses it for the sprite
  blitter's run-time generated drawing routines.

## `runtime/dos32/audio.c`, `audio.h`, `compat.h`

- `audio.c` and `audio.h` are upstream at the pinned commit (themepark-recomp's mixer with
  stream queues and the headless pump), except: the last frame of a stream block interpolates
  into the queued next block instead of holding (a step at every speech and movie block), the
  waveOut feeder runs at time-critical priority, and `audio_underruns()` counts the times the
  device played out every queued block. `compat.h` is a local shim that includes windows.h.
- The `runtime/present` files are no longer built: Stonekeep's presenter is
  `src/runtime/present/`, derived from them.
