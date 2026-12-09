#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "$0")"

if ! command -v cmake >/dev/null 2>&1; then
    echo "CMake is required. Install it with Homebrew: brew install cmake" >&2
    exit 1
fi

if ! command -v clang++ >/dev/null 2>&1 || ! command -v make >/dev/null 2>&1; then
    echo "Xcode Command Line Tools are required. Run: xcode-select --install" >&2
    exit 1
fi

if ! command -v git >/dev/null 2>&1; then
    echo "Git is required to fetch JUCE." >&2
    exit 1
fi

build_dir="build-macos"
cmake -S . -B "$build_dir" \
    -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" \
    -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0
cmake --build "$build_dir" --config Release --target RiSync_VST3 --parallel

plugin="$build_dir/RiSync_artefacts/Release/VST3/Aetheris.vst3"
if [[ ! -d "$plugin" ]]; then
    echo "Build completed but the expected VST3 bundle was not found: $plugin" >&2
    exit 1
fi

mkdir -p dist-macos
ditto "$plugin" dist-macos/Aetheris.vst3
echo "Universal macOS VST3 built at: dist-macos/Aetheris.vst3"
