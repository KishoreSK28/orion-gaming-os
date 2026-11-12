# ORION Game Sandbox

A game should receive **only the permissions it needs**. A game must not
receive unrestricted administrator or kernel privileges simply because it needs
GPU performance. Kernel security is never compromised to make a game work.

## Sandbox Design

### Default Permissions (Restricted)

By default, a game can:

- Read its own installation directory.
- Write to its own save directory.
- Access approved graphics interfaces (via validated kernel driver).
- Access audio services (via validated kernel driver).
- Access input services (keyboard, mouse, gamepad).
- Request network access (explicit permission required).

### Additional Permissions (On Request)

A game may request:

- Access to additional directories (user must approve).
- Network access (user must approve).
- Access to specific hardware devices (user must approve).

Permissions are requested at runtime and can be revoked by the user.

### Denied by Default

A game cannot:

- Access kernel memory or Ring 0.
- Access another process's memory.
- Read or write files outside its install/save directories without explicit permission.
- Access the network without explicit permission.
- Install drivers or kernel modules.
- Modify system files or other users' data.

## Permission Model

- **Capability-based:** Each permission is an unforgeable token granted by the OS.
- **Least privilege:** Games run with the minimum set of capabilities needed.
- **User consent:** The user is prompted before granting new or expanded permissions.
- **Revocation:** Permissions can be revoked at any time by the user.

## Trust Levels

| Trust Level | Examples | Permissions |
|-------------|----------|-------------|
| Official store games | Steam, GOG, Epic | Standard sandbox; user-approved additional permissions |
| DRM-free / independent | Direct downloads | Standard sandbox; treated per user trust decision |
| Unofficial repacks / third-party | Unknown sources | **Untrusted**; restricted sandbox; security warning displayed |

## Security Boundaries

- Games run in Ring 3 (user mode).
- Game memory is isolated from other processes.
- GPU access is mediated by validated kernel drivers (no direct MMIO/DMA from games).
- Filesystem access is restricted to declared paths.
- Network access requires explicit user consent.

## What is NOT in Scope for Phase 1

Phase 1 has no user-space, no process model, and no sandbox. All game sandbox
features are **planned** for Phase 7+.
