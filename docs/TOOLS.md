# Analysis tools

Portable, in the git-ignored `.tools/`; no system install. Downloaded 2026-12-27 from each project's GitHub releases.

| File | SHA-256 | Checked against |
|---|---|---|
| `OpenJDK21U-jdk_x64_linux_hotspot_21.0.13.1_2.tar.gz` (adoptium/temurin21-binaries) | `bb8a93f9ae6e7a693b2b721e85dbeff26ae1a77447985a8d7afcdd9c7cf6222e` | release page |
| `ghidra_12.1.4_PUBLIC_20260921.zip` (NationalSecurityAgency/ghidra) | `ddac49f903da9d5bac833e5cc79395098b9c33cfd3279be5f31bd00387d2d4db` | release page |
| `ghidra_12.1.4_PUBLIC_20261029_ghidra-emotionengine-reloaded.zip` (chaoticgd, v2.1.39) | `088369c4d7de43cc95dbf254936dfed45eae5eddfcaf8b928189344bcc6a4dac` | release page |
| `json.tar.xz` (nlohmann/json v3.11.3) | `d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d` | none published; the hash we received |

Unpack the first two into `.tools/`, the extension into `.tools/ghidra_12.1.4_PUBLIC/Ghidra/Extensions/`, the last into
`.tools/json/`. The SDK matcher (`ps2_analyzer`) then builds without fetching anything:

```
cmake -S . -B build/analyzer-build -G Ninja -DCMAKE_BUILD_TYPE=Release -DLCS_BUILD_ANALYZER=ON \
  -DCMAKE_C_COMPILER=/usr/lib/llvm-20/bin/clang -DCMAKE_CXX_COMPILER=/usr/lib/llvm-20/bin/clang++ \
  "-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON=$PWD/.tools/json/json"
cmake --build build/analyzer-build --target ps2_analyzer ps2_recomp -j 8
```

## From disc to function map
Only needed to rebuild the map; `game/lcs/` already holds the result.

1. `python3 tools/ghidra_analyze.py`: functions, in `ghidra/export/`
2. `python3 tools/find_missing_functions.py build/elf/SLUS_214.23 ghidra/export/functions.csv`: what Ghidra missed
3. `ps2_analyzer`: Sony library functions, in `build/analyzer/analyzer.toml`
4. `python3 tools/recompile.py`: merges these with `game/lcs/overrides.toml`, then writes `generated/ee`
