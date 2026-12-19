# Build instructions

## Toolchain

USB Loader GX requires devkitPPC (part of devkitPro). The repo ships a `Dockerfile`
that pins the exact image, so Docker is the safest build path on macOS/Linux without
Windows.

### Docker build (recommended)

```
docker build -o . .
```

This runs `make zip -j<nproc>` inside `devkitpro/devkitppc:20250527` and copies
`usbloader_gx.zip` to the current directory. The ZIP contains `boot.dol` and
`meta.xml` ready to drop in `sd:/apps/usbloader_gx/`.

### Native build

If devkitPPC is installed locally:

```
export DEVKITPPC=/path/to/devkitPPC
make
```

Output is `boot.dol`. Run `make zip` to also produce `usbloader_gx.zip`.

The Makefile errors immediately if `DEVKITPPC` is unset.

## GitHub Actions

The repo has a workflow (`.github/workflows/`) that can be triggered manually.
Use it as the fallback if Docker is unavailable.

## Source directories compiled

The Makefile's `SOURCES` list covers every subdirectory under `source/`. Adding a new
subdirectory requires adding it to that list; there is no glob — it must be explicit.
