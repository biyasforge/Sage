# Sage

An AI advisor for Skyrim Special Edition / Anniversary Edition (SKSE plugin).
Ask by text or voice and Sage answers from your real game: stats, enemies, quests,
inventory, spells and every record in your load order.

Download and player guide: on Nexus Mods (search "Sage" by BiyasForge). `SETUP.txt` is the player guide.

## Build

Requirements: Windows, Visual Studio 2022 Build Tools (C++ workload), Git, CMake and Ninja.

Run `build.bat`. It downloads CommonLibSSE-NG, whisper.cpp and vcpkg, then builds.
The first build takes 30-50 minutes. The DLL ends up in the `out` folder;
`build-log.txt` has the details.

Unit tests (Linux, any C++20 compiler): `tests/run_tests.sh`.

## License

Copyright (C) 2026 BiyasForge.

Sage is free software: you can redistribute it and/or modify it under the terms of the
GNU General Public License as published by the Free Software Foundation, either version 3
of the License, or (at your option) any later version. It is distributed WITHOUT ANY
WARRANTY. See [LICENSE.txt](LICENSE.txt).

## Third-party code

- [CommonLibSSE-NG](https://github.com/alandtse/CommonLibVR) (GPL-3.0-or-later with exceptions)
- [whisper.cpp](https://github.com/ggml-org/whisper.cpp) (MIT), offline speech recognition
- [SKSE Menu Framework](include/LICENSE-SKSEMenuFramework.txt) header (MIT)
- [sherpa-onnx](https://github.com/k2-fsa/sherpa-onnx) C API header (Apache-2.0), `include/sherpa-onnx`; the runtime and the Kokoro voice model (Apache-2.0) ship only in the optional "Sage - Natural Voices" download (`tools/make-natural-voices.bat`)
- nlohmann/json, SimpleIni, spdlog, xbyak, DirectXTK, rapidcsv (via vcpkg, each under its own license)
- fmt (MIT-style, used by spdlog), OpenVR headers (Valve, BSD-3-Clause) and hde64 (Vyacheslav Patkov, BSD-style), included through CommonLibSSE-NG / spdlog
- `tools/builtin-ai`: notices for the optional Built-in AI (llama.cpp, MIT; Qwen model, Apache-2.0)
