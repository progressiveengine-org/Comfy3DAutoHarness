# Comfy3DAutoHarness

`Comfy3DAutoHarness` is a lightweight, zero-bloat **C++20** headless daemon (`AGPL-3.0-only`) that bridges a GitHub repository with a local **ComfyUI** 3D-generation workstation (for example, an Arch Linux box with an NVIDIA RTX 3090 Ti running **Microsoft TRELLIS-2** or **Tencent Hunyuan3D-2.1**).

## What It Does

1. **Watches a GitHub repository** (`git fetch` / `git pull --rebase`) for new or updated reference images inside a configured inbox folder (e.g., `assets/3d_inbox/`).
2. **Supports 3 input layouts automatically:**
   - **Single image** (`prop.png`) -> routes to your single-view workflow (e.g., `TRELLIS-2`).
   - **4-view turnaround sheet** (`prop_turnaround.jpg`) -> automatically segments and slices the 16:9 studio sheet into 4 square `768x768` views (`front`, `side`, `back`, `iso`) using native `libpng`/`libjpeg`, then routes to your multi-view workflow (e.g., `Hunyuan3D-2.1`).
   - **Per-asset directory** (`prop/{front,side,back,iso}.png` + optional `meta.json`) -> uploads all views and respects per-asset overrides (`seed`, `target_height_m`, `max_triangles`, `workflow_mode`).
3. **Dispatches jobs to local ComfyUI HTTP API** (`/upload/image` -> `/prompt` -> `/history/{id}` -> `/view`) using pure C++20 POSIX sockets and a built-in RFC 8259 JSON engine (zero external HTTP/JSON libraries).
4. **Optionally finalizes meshes with headless Blender** (`scripts/blender_finalize_glb.py`): grounds pivot to `Z = 0`, scales to real-world meters, decimates to triangle budget, downscales textures, and renders a PNG preview.
5. **Tracks inputs by SHA-256** (`comfy3d_manifest.json`) so unchanged assets are never regenerated, then **commits and pushes** the resulting `.glb` and manifest back to GitHub automatically.

## Dependencies (Arch Linux)

```bash
sudo pacman -S --needed cmake ninja gcc git libpng libjpeg-turbo
```

## Build & Test

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

## Quick Start

1. Copy and edit the config:
   ```bash
   cp config.example.toml config.toml
   $EDITOR config.toml
   ```
2. Export your ComfyUI graph using **Save (API Format)** and replace the image filename(s) with placeholders:
   - Single-view: `{{IMAGE_PRIMARY}}`, `{{OUTPUT_PREFIX}}`, `{{SEED}}`
   - Multi-view: `{{IMAGE_FRONT}}`, `{{IMAGE_SIDE}}`, `{{IMAGE_BACK}}`, `{{IMAGE_ISO}}`, `{{OUTPUT_PREFIX}}`, `{{SEED}}`
3. Verify your workflow JSON:
   ```bash
   ./build/comfy3d-harness validate-workflow workflows/hunyuan3d_multiview.json
   ```
4. Test a single sync pass:
   ```bash
   ./build/comfy3d-harness run-once --config config.toml
   ```
5. Run continuously as a `systemd --user` service on Arch Linux:
   ```bash
   mkdir -p ~/.config/systemd/user
   cp systemd/comfy3d-harness.service ~/.config/systemd/user/
   systemctl --user daemon-reload
   systemctl --user enable --now comfy3d-harness.service
   journalctl --user -u comfy3d-harness.service -f
   ```

## CLI Reference

- `comfy3d-harness watch --config <config.toml>` - Continuous polling loop with clean `SIGINT`/`SIGTERM` shutdown.
- `comfy3d-harness run-once --config <config.toml>` - Execute one sync/generate/push cycle and exit.
- `comfy3d-harness status --config <config.toml>` - Print current `comfy3d_manifest.json` summary.
- `comfy3d-harness slice <turnaround_image> <out_dir> [--tile-size 768]` - Manually split a 4-view studio turnaround sheet into 4 square PNGs.
- `comfy3d-harness validate-workflow <workflow_api.json>` - Parse JSON and list detected template placeholders.

## License

Licensed under the **GNU Affero General Public License v3.0 only (`AGPL-3.0-only`)**. See [LICENSE](LICENSE).
