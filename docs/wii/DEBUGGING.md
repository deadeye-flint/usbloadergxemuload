# On-device logging with `gprintf` (general reference)

How debug output works in USB Loader GX and the one performance pitfall that matters.
Applies to any debugging in this codebase. The ROM launcher's specific log trace and
failure triage live in [../features/ROM_LAUNCHER.md](../features/ROM_LAUNCHER.md).

---

## Sinks

All debug output goes through `gprintf()` (`source/gecko.c`). It has two possible
sinks, chosen at compile time:

- **USB Gecko (default).** Output goes over a USB Gecko hardware debug adapter in the
  memory-card slot. With no Gecko attached, `gprintf()` returns immediately and
  **nothing is recorded**.
- **File (`DEBUG_TO_FILE`).** With `#define DEBUG_TO_FILE` at the top of
  `source/gecko.c` (shipped commented out, line ~8), every call instead **appends**
  to **`sd:/debug.txt`**. No extra hardware — the easiest on-device method.

```c
// source/gecko.c, ~line 8
// #define DEBUG_TO_FILE      // uncomment to log to sd:/debug.txt
```

**`NDEBUG` does not silence `gprintf`.** The Makefile builds with `-DNDEBUG`, but
that has no effect on `gprintf`. Only `#define NO_DEBUG` (`source/gecko.h`) compiles
the calls out entirely, and the Makefile does not set it — so the calls are always
present and just need a sink.

Workflow: enable `DEBUG_TO_FILE`, rebuild, run, pull the SD card, read
`sd:/debug.txt`. **Revert `DEBUG_TO_FILE` (and any verbose logging) before any
release build.**

### Caveats

- **Append mode:** the file accumulates across boots. Delete `sd:/debug.txt` between
  runs to keep each run separate.
- Messages emitted **before the SD card is mounted are lost**.

---

## ⚠ `gprintf` is expensive per call — never log in a hot loop

With `DEBUG_TO_FILE` on, **each** `gprintf` does a full
`fopen("sd:/debug.txt","a")` → `fwrite` → `fclose`:

- the `"a"` open seeks to EOF (libfat walks the cluster chain) and `fclose` forces a
  real SD write + FAT/dir-entry update — **both costs grow with the file size**;
- so logging inside a per-item or per-frame loop gets **progressively slower** as the
  file grows, never resets within a session, and contends for the SD bus with any
  other SD I/O.

This manifested here as ROM channel-icon generation starting fast and crawling worse
over time (a multi-line `gprintf` per icon); removing the per-icon log fixed it.

**Rules:**
- Keep `gprintf` to **rare / one-shot** events (startup, boot, error paths).
- Never put it in a per-item or per-frame loop. If you must trace a loop, gate it
  behind a `#define` and remove it after.
- Don't "optimize" it into a persistent `FILE*`: the fopen/fclose-per-call design is
  **intentional** — a crash still leaves a complete, flushed log. Just don't call it
  hot.
