# FastLoading32

Initial AML plugin scaffold for GTA San Andreas Android v2.00, ARM32 (`armeabi-v7a`).

## Build

Run the **Build FastLoading32** workflow in GitHub Actions. It fetches the AML Plugin SDK and AML template dependencies, builds the shared library, and uploads `libFastLoading32.so` as an artifact.

## Current stage

Version 0.1.0 only verifies that AML loads the plugin and writes a log entry. It does **not yet claim to accelerate loading**. The next stage is to verify the exact loading/streaming call path for GTA SA v2.00 ARM32, then add measured, safe optimizations without skipping required assets or changing game data structures blindly.
