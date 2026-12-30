# Build

USB Loader GX requires **devkitPPC** (part of devkitPro). The repo pins the exact
image in its `Dockerfile`, so Docker is the simplest self-contained build on
macOS/Linux. This fork is primarily built via **GitHub Actions CI** (see below).

## Docker (self-contained)

```
docker build -o . .
```

Runs `make zip -j<nproc>` inside `devkitpro/devkitppc:20250527` and copies
`usbloader_gx.zip` to the current directory. The ZIP contains `boot.dol` + `meta.xml`
ready to drop in `sd:/apps/usbloader_gx/`.

## Native

If devkitPPC is installed locally:

```
export DEVKITPPC=/path/to/devkitPPC
make          # -> boot.dol
make zip      # -> boot.dol + usbloader_gx.zip
```

The Makefile errors immediately if `DEVKITPPC` is unset.

## Fork CI (the build path for this project)

The fork builds on GitHub Actions — the workflow is `.github/workflows/main.yml`,
building with `make release` inside `devkitpro/devkitppc:20250527`.

- Fork: `https://github.com/deadeye-flint/usbloadergxemuload`
- Working branch: `emulator-support`
- Trigger: push to any branch, or manual dispatch from the Actions tab
- The repo variable **`ALLOW_UPLOADS=true`** must be set for artifacts to upload
- Artifact contains `apps/usbloader_gx/{boot.dol, icon.png, meta.xml}`
- **Deploy:** unzip the artifact and copy `apps/usbloader_gx/` to the SD card root,
  replacing the existing install

Push to trigger a build rather than compiling locally.

## Notes

- `meta.xml` is gitignored; it's generated at build time by `makexml.sh` (called from
  the Makefile).
- The Makefile's `SOURCES` list covers every subdirectory under `source/`; new `.cpp`
  files in an already-listed directory are auto-compiled (wildcard), but a **new
  subdirectory** must be added to `SOURCES` explicitly (no glob at the directory level).
- Images in `data/images/` are embedded via `source/themes/filelist.h` and need manual
  registration; binaries in `data/binary/` (e.g. `rom_banner*.bnr`) are auto-swept by
  `filelist.sh`. See [features/ROM_LAUNCHER.md](features/ROM_LAUNCHER.md) §4 and
  [DEV_TOOLS.md](DEV_TOOLS.md) §2.
