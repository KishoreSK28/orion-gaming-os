# ORION Game Hub

The ORION Game Hub is an **optional** user-space application that combines games
from different supported launchers into a single library view. It is **not** a
mandatory dependency of the operating system.

## Purpose

- Combine games from Steam, GOG, Epic Games Store, itch.io, and other sources.
- Allow users to add games manually from local directories.
- Support legitimate free and open-source games.
- Provide game compatibility information.
- Manage game installations and storage.
- Support mod management.
- Display security warnings for untrusted games.
- Offer optional discovery of affordable and free games.

## Boundaries

- The Game Hub is optional. Users can launch games directly without it.
- The Game Hub must never force purchases through an ORION-exclusive marketplace.
- The Game Hub does not silently monitor users' game libraries.
- The Game Hub does not implement DRM circumvention.
- The Game Hub does not advertise piracy or copyright infringement.

## Security

- Runs in Ring 3 like any other application.
- Subject to the same sandbox and permission model as other user applications.
- Does not have kernel privileges.
- Cannot modify system files or other users' data.
- Displays transparent security warnings for untrusted games (e.g., unofficial repacks).

## What is NOT in Scope for Phase 1

Phase 1 is a minimal bootable kernel. The Game Hub is a user-space application
planned for Phase 8+. No Game Hub code exists in the repository yet.
