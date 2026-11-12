# ORION Game Distribution Strategy

ORION supports **multiple game distribution methods**. Gaming should not be
restricted to one company, one store, one launcher, or one distribution
ecosystem.

## Supported Distribution Methods

| Method | Status | Notes |
|--------|--------|-------|
| Steam | Planned | Client installation and game launching |
| GOG | Planned | DRM-free installers and games |
| Epic Games Store | Planned | Client installation and game launching |
| itch.io | Planned | Indie games and game jams |
| DRM-free games | Planned | Direct installation from downloaded files |
| Free-to-play games | Planned | No purchase required |
| Open-source games | Planned | Source-available games, natively ported |
| Independently distributed games | Planned | Direct-from-developer installers |
| User-provided installers and game files | Planned | Add games from local directories |

## Library Management

- Users can add games from their own directories.
- Users manage their game libraries without depending on a mandatory proprietary launcher.
- The ORION Game Hub is **optional**, not a mandatory dependency.
- No ORION-exclusive store is required to purchase or play games.

## Trust Boundaries

- **Official stores (Steam, GOG, Epic, itch.io):** Trusted by the user; games distributed through normal channels.
- **DRM-free and independently distributed games:** Treated according to the user's trust decision; ORION does not vouch for them.
- **Unofficial game repacks and third-party downloads:** Treated as **untrusted software**. Runs in the game sandbox with restricted permissions.
- ORION does not silently monitor users' personal game libraries.
- ORION does not automatically delete user-provided game files merely because their source is unknown.
- Security risks are explained transparently to the user.

## Legal and Licensing

- ORION does not implement DRM circumvention.
- ORION does not advertise piracy or copyright infringement.
- Users are responsible for complying with applicable copyright and software licensing requirements for games they install.
- Third-party launchers and stores remain under their respective vendors' terms of service.

## What is NOT in Scope for Phase 1

Phase 1 is a minimal bootable kernel with no user-space, no graphics drivers,
and no game launcher. All game distribution features are **planned** for later
phases (Phase 7+ for the game sandbox, Phase 8+ for the Game Hub).
