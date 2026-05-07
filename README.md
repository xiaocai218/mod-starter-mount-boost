# mod-starter-mount-boost

Starter movement tuning module for AzerothCore on the `Playerbot` branch.

## Current scope

- configurable out-of-combat unmounted movement multiplier
- configurable ground mount movement multiplier
- configurable flying mount movement multiplier
- optional application to playerbots

## Current deployment note

Starter riding and starter mount grants are provisioned through
`acore_world.playercreateinfo_spell_custom` in the current deployment.
The module itself is used for movement-speed handling.

## Config keys

- `StarterMountBoost.Enable`
- `StarterMountBoost.GroundMultiplier`
- `StarterMountBoost.FlyingBonusPercent`
- `StarterMountBoost.OutOfCombatUnmountedMultiplier`
- `StarterMountBoost.ApplyToPlayerbots`

## Runtime config path

`/data/azerothcore/env/dist/etc/modules/mod_starter_mount_boost.conf`

## Build and deploy

```bash
cd /data/azerothcore/wotlk/build
make -j4 install
systemctl --user restart acore-worldserver.service
```
