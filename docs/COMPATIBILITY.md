# Compatibility

Supported environment: game 1.0.2.1, LarpCity v1.3.1-rc.3-test1, Windows x64 and DirectX 12. `gta6_mem.hpp` defines the supported image size/GUID and structure offsets.

The assistant uses Larp's mods loader, DirectX 12 swap chain and game-thread snapshot callback. The module remains loaded until process exit; DLL updates require a restart.

Native entity references are opaque 16-byte values. They are not interchangeable with entity pointers or the assistant's ECS handle. Cover calls require an initialized game execution context and a valid ignored-player reference. An unknown/failed query does not qualify a target as clear.

Bone and camera data are acquired for the same game update. Visibility coloring has a separate bounded visual smoothing step; smoothing does not extend tracking eligibility. Target identity, source/target motion, query age, and current cover state still constrain tracking.

World velocity is taken from the verified native entity path. No vehicle velocity is added a second time. For a ped in a vehicle, its own world position and the carrier's position are distinct inputs; the model does not add the carrier transform to an already-world-space ped position.

The aiming ray, physical weapon muzzle and firing-request origin have separate validity checks. Cover is rechecked during the shot path. Moving-target prediction requires valid velocity and supported projectile speed.

Friendly filtering checks player-controlled entities, the other protagonist, group members and protected relationships before ordinary damage eligibility. Regression tests cover these rules with synthetic data.
