# Publication validation

The source snapshot was prepared on 2026-12-11 from the user's final assistant source. Existing gameplay regression tests are retained. Publication changes are limited to portable build scripts, installation/mode separation, data/font paths, visible credits and documentation.

The DLL's game behavior was previously exercised by the user on game build 1.0.2.1 with LarpCity v1.3.1-rc.3-test1. The user confirmed stable bone colors, matching cover/lock decoration, removal of the observed near-ped/vehicle-ped delay, and improved moving-target hits. That observation is limited to the reported scenes, not all missions or weapons.

Publication checks completed on Windows x64 with MSVC 19.44.35229.0:

- `build_release.bat`: compiled and linked the DLL successfully, with all outputs under `build`.
- `test.bat`: existing skeleton bounds/pose/projection/friendly-protection regression, cover sampling/color regression, and moving-target prediction regression all passed.
- Windows PowerShell 5 `tests/install_regression.ps1`: installation to a Unicode/space path, preservation and backup of existing configuration, assistant/ordinary mode separation, DLL hash equality and repeated installation passed. Missing/duplicate markers and invalid PowerShell syntax are rejected before modifying the configuration or DLL.
- Source review: game logic in the core/memory/cover/prediction implementation is retained. Runtime file paths and system font/DXGI paths now resolve from the host/environment instead of the author's drive.

Pure unit tests and installer fixtures do not prove game-native ABI safety on another version, nor do they substitute for in-game testing of the newly packaged build. This publication build was not loaded into the user's current game.

The real installers from both repositories were also tested together in both orders (Larp configuration first and assistant first). Normal/assistant modes, inherited-environment cleanup, argument forwarding, preservation of personal configuration and installed DLL hashes passed in isolated fixtures without running the game.

The source repository excludes the separate experimental WorldSmith story-skip tool, its crash investigation, private saves, local diagnosis transcripts, compiler outputs and game assets. The binary release adds only the compiled assistant DLL, with its installer, documentation and license notices.
