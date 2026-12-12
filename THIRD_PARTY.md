# Third-party material and provenance

| Material | Source | Use | License |
|---|---|---|---|
| WorldSmith | [worldsmithh/WorldSmithTrainerVI](https://github.com/worldsmithh/WorldSmithTrainerVI) | Structure/RVA research and methods already credited in `assistant_core.hpp`, `assistant_ui.cpp`, and `gta6_mem.hpp` | GPL-3.0-or-later plus author-attribution preservation; [notice](third_party/worldsmith/NOTICE.md) |
| Kerosene | [ACDevkit/Kerosene at ceb9154eab26385e9837bc8ff809ce5fcecc3049](https://github.com/ACDevkit/Kerosene/tree/ceb9154eab26385e9837bc8ff809ce5fcecc3049) | Cover-query method and native/relationship/motion research reference | [MIT](third_party/kerosene/LICENSE) |
| Dear ImGui | [ocornut/imgui v1.91.8](https://github.com/ocornut/imgui/tree/v1.91.8) | Vendored UI core, Windows and DirectX 12 backends | [MIT](imgui/LICENSE.txt); additional embedded notices retained |
| GTA VI NativeDB via ViceHook | [0x000NULL/vicehook at 10d4c35f53aa0e273ed12e2139699e6cd7b00ed9](https://github.com/0x000NULL/vicehook/tree/10d4c35f53aa0e273ed12e2139699e6cd7b00ed9) | Reference for native names, IDs, argument types and contracts; the complete database and ViceHook DLL are not included | [CC BY 4.0](third_party/nativedb/LICENSE) |

ViceHook identifies its NativeDB source as [modpapi/scripthook-vi](https://github.com/modpapi/scripthook-vi), `nativedb/db/1794606036/native_table_full.json`, commit `505c54a`. Native wrappers in this assistant are adapted for the supported local build and are not unmodified database exports. No ScriptHook VI or MinHook binary/library is linked.

The original WorldSmith commit used for the earliest assistant prototype was not recorded in the available source. This publication preserves its existing source attribution and the full upstream notice checked against the [STuchu mirror at ef4f3ca9a1dccbc6b03efbc39118f0f6408de1dc](https://github.com/STuchu/WorldSmithTrainerVI/tree/ef4f3ca9a1dccbc6b03efbc39118f0f6408de1dc); that mirror commit is the provenance of the notice copy, not a claim that it was the prototype's source revision.

Local development also checked selected native contracts against the matching game image. Game executables, decompiled function dumps, IDA databases, raw memory dumps and user data are excluded. This package is source for an offline single-player mod, not a redistribution of the game.
