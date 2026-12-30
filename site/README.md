# `cel-cpp` Web Site & WASM Playground

This directory contains the static site workspace for `cel-cpp`, currently
hosting the browser-based WebAssembly playground and structured so documentation
pages can be added alongside it without reorganizing the build or WASM pipeline.

## Directory Layout

```text
site/
├── wasm/        # Isolated Bazel module (`emsdk`) compiling //cel-cpp/tools/playground:engine to WASM
└── web/         # Lightweight Vite + TypeScript static frontend
    ├── public/wasm/           # Build destination for cel_playground.{js,wasm} (gitignored)
    └── src/playground/        # Self-contained playground module (worker, client, UI)
```

Future documentation pages can be added under `site/docs/` (or integrated into
`site/web/` via Astro Starlight / VitePress) while importing `site/web/src/playground/`
directly.

## Local Development

### 1. Build the WASM binary

Requires `bazelisk` (Bazel 8.7.0 is downloaded automatically via `.bazelversion`):

```bash
cd site/web
npm install
npm run build:wasm
```

This compiles `site/wasm//:cel_playground_wasm` hermetically via Emscripten and
copies `cel_playground.js` and `cel_playground.wasm` into `site/web/public/wasm/`.

### 2. Run the local dev server

```bash
cd site/web
npm run dev
```

### 3. Build static output (for GitHub Pages)

```bash
cd site/web
npm run typecheck
BASE_PATH=/cel-cpp/ npm run build
```

## Deploying to GitHub Pages

Enable **Settings → Pages → Source: GitHub Actions** in your repository, then
manually trigger the **Deploy Site (GitHub Pages)** workflow
(`.github/workflows/pages.yml`) from the **Actions** tab.
