# Changelog

## 0.2.0 — 2026-12-04 (Clean-Room On-Device Cranelift Lazy JIT Edition)
- **Clean-Room On-Device Cranelift Lazy JIT (`jit/`, `runtime/src/w64_jit.c`, `runtime/src/modules_lazy.c`):**
  - Replaced AOT statically lifted game code with an embedded `iced-x86` + Cranelift (`0.138`) ARM64/x86-64 JIT (`libhatjit.a`) that translates `Binaries/Win64/HatinTimeGame.exe` on-device at runtime with persistent disk caching (`user/jit_cache/`) and W^X-safe concurrent code emission.
  - Dynamic PE Import Directory (`DataDirectory[1]`) binding in `runtime/src/modules.c` (`463/463` imports bound at runtime, `0` not implemented) while keeping the native C `lzo1x_decompress_safe` override (`0x140001050`) active via `w64_for_each_override`.
  - **Zero copyrighted game code** in the resulting `3.7 MiB` APK (`HatInTime-Android-Lazy-0.2.0.apk`, SHA-256 `446c0e1683c43d826643359c9c38ebec04fe2f6610b3546153cb8f73e0d10438`), enabling direct clean-room APK releases on GitHub; AOT static build mode remains available via `./build.sh "/path/to/A Hat in Time"`.
- **Bilingual Android Launcher (EN + DE) & JIT Cache Control (`Launcher.java`, `GameImporter.java`, `res/values*/strings.xml`):**
  - Full automatic English (`res/values/strings.xml`) and German (`res/values-de/strings.xml`) localization following Android system language across launcher UI, SAF folder importer, and ZIP/ZIP64 unpacker.
  - Added Lazy JIT edition subtitle, one-tap **Clear JIT Cache** button with live cache size readout, and version-agnostic PC EXE import in Lazy JIT mode.

## 0.1.0 — 2026-11-26
- First Android arm64 release (`ch.plum.hatintime`): static recompilation of `Binaries/Win64/HatinTimeGame.exe` (48,095 functions across 126 generated C units, 0 lift errors).
- Direct3D 9 SM3 backend over DXVK Native 1.9.2b (Vulkan 1.1) with persistent Adreno `VkPipelineCache`, lock-free `dxvk-async` pipeline compilation, and AArch64 C++ member-pointer ABI support for `Clear`/`Present`/`CreateDevice`/`Reset`.
- Native XAudio2.7 COM mixer + `stb_vorbis` Ogg Vorbis audio over SDL3 (48 kHz stereo), handling UE3's `OggSeekCallback` offset return value and `ds == vf` aliasing.
- Native C `lzo1x_decompress_safe` override (`0x140001050`), verified byte-for-byte against the lifted version (~5× faster startup and map loads).
- Physical gamepad support (XInput via SDL3), on-screen `PadView` (left stick, A/B/X/Y, LB/RB/LT/RT, Back/Start, right-half camera drag, `Pad ✕` toggle), and touch menu support.
- Pure-Java `FileChannel` ZIP/ZIP64 and SAF folder importer with SHA-256 verification of `Binaries/Win64/HatinTimeGame.exe`, plus synchronous Android background/resume lifecycle.
- Verified on AYN Odin 3 (Snapdragon 8 Elite / Adreno 830, 1280×720): steady 59.6–60.0 fps across intro, 3D title screen (incl. Seal the Deal & Nyakuza Metro), file select, and Spaceship gameplay (`p50 = 16.6–17.1 ms`, `0` frames ≥ 30 ms steady-state).
