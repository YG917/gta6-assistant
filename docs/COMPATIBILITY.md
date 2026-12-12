# Supported build and native-call boundaries

The hard-coded structure layout and native inner-function contracts were checked for the game 1.0.2.1 image. `gta6_mem.hpp` contains the expected image size/GUID and fixed offsets. Treat another image as a porting task, even when a window and menu still appear.

The assistant runs through Larp's native mods loader. It uses the host's actual DirectX 12 swap chain and game-thread snapshot callback; it is not a standalone injector. The module pins itself until process exit because callbacks must never return into an unmapped DLL.

Native entity references are opaque 16-byte values. They are not interchangeable with entity pointers or the assistant's ECS handle. Cover calls require an initialized game execution context and a valid ignored-player reference. An unknown/failed query does not qualify a target as clear.

Bone and camera data are acquired for the same game update. Visibility coloring has a separate bounded visual smoothing step; smoothing does not extend tracking eligibility. Target identity, source/target motion, query age, and current cover state still constrain tracking.

World velocity is taken from the verified native entity path. No vehicle velocity is added a second time. For a ped in a vehicle, its own world position and the carrier's position are distinct inputs; the model does not add the carrier transform to an already-world-space ped position.

The aiming ray, physical weapon muzzle, and the eventual firing request origin can differ. The code retains their validity checks and rechecks cover during the actual shot path. A visible target decoration is not a guarantee that every weapon or shot request will hit. Moving-target prediction requires valid velocity and supported projectile speed.

Friendly filtering rejects known player-controlled entities, the other protagonist, group members and protected relationships before ordinary damage eligibility. Some missions may use additional script-only protections that have not been observed. Unit tests exercise the supported rules with synthetic data; they do not establish every mission's flags.

These are integration constraints, not replacements for a game SDK contract. Raw game executables, decompiler dumps, IDA databases and private runtime logs are not part of the source distribution.
