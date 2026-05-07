/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license.
 */

#include "ConfigValueCache.h"
#include "Log.h"
#include "Player.h"
#include "Playerbots.h"
#include "ScriptMgr.h"

#include <cmath>
#include <unordered_map>

enum class StarterMountBoostConfig
{
    ENABLED,
    GROUND_MULTIPLIER,
    FLYING_BONUS_PERCENT,
    OUT_OF_COMBAT_UNMOUNTED_MULTIPLIER,
    APPLY_TO_PLAYERBOTS,

    NUM_CONFIGS,
};

class StarterMountBoostConfigData : public ConfigValueCache<StarterMountBoostConfig>
{
public:
    StarterMountBoostConfigData() : ConfigValueCache(StarterMountBoostConfig::NUM_CONFIGS) { }

    void BuildConfigCache() override
    {
        SetConfigValue<bool>(StarterMountBoostConfig::ENABLED, "StarterMountBoost.Enable", true);
        SetConfigValue<float>(StarterMountBoostConfig::GROUND_MULTIPLIER, "StarterMountBoost.GroundMultiplier", 1.5625f);
        SetConfigValue<float>(StarterMountBoostConfig::FLYING_BONUS_PERCENT, "StarterMountBoost.FlyingBonusPercent", 150.0f);
        SetConfigValue<float>(StarterMountBoostConfig::OUT_OF_COMBAT_UNMOUNTED_MULTIPLIER,
            "StarterMountBoost.OutOfCombatUnmountedMultiplier", 1.0f);
        SetConfigValue<bool>(StarterMountBoostConfig::APPLY_TO_PLAYERBOTS, "StarterMountBoost.ApplyToPlayerbots", false);
    }
};

static StarterMountBoostConfigData sStarterMountBoostConfig;

namespace
{
constexpr uint32 SPELL_APPRENTICE_RIDING = 33388;
constexpr uint32 SPELL_HUMAN_MOUNT = 472;
constexpr uint32 SPELL_ORC_MOUNT = 6654;
constexpr uint32 SPELL_DWARF_MOUNT = 6898;
constexpr uint32 SPELL_NIGHTELF_MOUNT = 8394;
constexpr uint32 SPELL_UNDEAD_MOUNT = 17462;
constexpr uint32 SPELL_TAUREN_MOUNT = 18990;
constexpr uint32 SPELL_GNOME_MOUNT = 10969;
constexpr uint32 SPELL_TROLL_MOUNT = 8395;
constexpr uint32 SPELL_BLOODELF_MOUNT = 34795;
constexpr uint32 SPELL_DRAENEI_MOUNT = 35710;

constexpr uint32 CHECK_INTERVAL_MS = 1000;
constexpr float EPSILON = 0.001f;

struct SpeedState
{
    uint32 elapsedMs = 0;
    uint32 configVersion = 0;
    uint32 mountId = 0;
    bool starterGrantResolved = false;
    bool mounted = false;
    bool inCombat = false;
    bool flyingMount = false;
    bool enabled = false;
    float appliedRunRate = 0.0f;
    float appliedFlightRate = 0.0f;
    bool initialized = false;
};

std::unordered_map<ObjectGuid::LowType, SpeedState> sSpeedStates;
uint32 sConfigVersion = 0;

bool IsPlayerbot(Player* player)
{
    return player && player->GetSession() && player->GetSession()->IsBot();
}

bool IsEligiblePlayer(Player* player)
{
    if (!player || !player->GetSession() || !sStarterMountBoostConfig.GetConfigValue<bool>(StarterMountBoostConfig::ENABLED))
        return false;

    if (!sStarterMountBoostConfig.GetConfigValue<bool>(StarterMountBoostConfig::APPLY_TO_PLAYERBOTS) && IsPlayerbot(player))
        return false;

    return true;
}

bool IsStarterGrantEligiblePlayer(Player* player)
{
    return IsEligiblePlayer(player) && !IsPlayerbot(player);
}

uint32 GetStarterMountSpell(Player* player)
{
    switch (player->getRace())
    {
        case RACE_HUMAN:
            return SPELL_HUMAN_MOUNT;
        case RACE_ORC:
            return SPELL_ORC_MOUNT;
        case RACE_DWARF:
            return SPELL_DWARF_MOUNT;
        case RACE_NIGHTELF:
            return SPELL_NIGHTELF_MOUNT;
        case RACE_UNDEAD_PLAYER:
            return SPELL_UNDEAD_MOUNT;
        case RACE_TAUREN:
            return SPELL_TAUREN_MOUNT;
        case RACE_GNOME:
            return SPELL_GNOME_MOUNT;
        case RACE_TROLL:
            return SPELL_TROLL_MOUNT;
        case RACE_BLOODELF:
            return SPELL_BLOODELF_MOUNT;
        case RACE_DRAENEI:
            return SPELL_DRAENEI_MOUNT;
        default:
            return 0;
    }
}

void TeachStarterSpells(Player* player)
{
    if (!IsStarterGrantEligiblePlayer(player))
        return;

    LOG_INFO("module", "SMB starter grant begin: guid={}, name={}, race={}, class={}, level={}",
        player->GetGUID().GetCounter(), player->GetName(), player->getRace(), player->getClass(), player->GetLevel());

    if (!player->HasSpell(SPELL_APPRENTICE_RIDING))
        player->learnSpell(SPELL_APPRENTICE_RIDING);

    uint32 const mountSpell = GetStarterMountSpell(player);
    if (mountSpell && !player->HasSpell(mountSpell))
        player->learnSpell(mountSpell);

    LOG_INFO("module", "SMB starter grant end: guid={}, riding={}, mountSpell={}, hasMount={}",
        player->GetGUID().GetCounter(), player->HasSpell(SPELL_APPRENTICE_RIDING), mountSpell, mountSpell ? player->HasSpell(mountSpell) : 0);
}

bool NeedsStarterSpellRecovery(Player* player)
{
    if (!IsStarterGrantEligiblePlayer(player) || player->GetLevel() != 1)
        return false;

    uint32 const mountSpell = GetStarterMountSpell(player);
    return !player->HasSpell(SPELL_APPRENTICE_RIDING) || (mountSpell && !player->HasSpell(mountSpell));
}

bool CanGrantStarterSpellsNow(Player* player)
{
    return player && player->GetSession() && !player->GetSession()->PlayerLoading() && !player->isBeingLoaded();
}

void EnsureStarterSpells(Player* player)
{
    if (!player || !IsStarterGrantEligiblePlayer(player))
        return;

    bool const firstLogin = player->HasAtLoginFlag(AT_LOGIN_FIRST);
    bool const needsRecovery = NeedsStarterSpellRecovery(player);

    if (!firstLogin && !needsRecovery)
        return;

    if (!CanGrantStarterSpellsNow(player))
    {
        LOG_INFO("module", "SMB starter grant deferred: guid={}, name={}, firstLogin={}, needsRecovery={}, playerLoading={}, beingLoaded={}",
            player->GetGUID().GetCounter(), player->GetName(), firstLogin, needsRecovery,
            player->GetSession() ? player->GetSession()->PlayerLoading() : false, player->isBeingLoaded());
        return;
    }

    TeachStarterSpells(player);
    player->SaveToDB(false, false);

    uint32 const mountSpell = GetStarterMountSpell(player);
    LOG_INFO("module", "SMB starter grant saved: guid={}, name={}, firstLogin={}, needsRecovery={}, riding={}, mountSpell={}, hasMount={}",
        player->GetGUID().GetCounter(), player->GetName(), firstLogin, needsRecovery,
        player->HasSpell(SPELL_APPRENTICE_RIDING), mountSpell, mountSpell ? player->HasSpell(mountSpell) : 0);
}

void RestoreBaselineSpeed(Player* player, SpeedState& state)
{
    player->UpdateSpeed(MOVE_RUN, false);
    player->UpdateSpeed(MOVE_FLIGHT, false);

    state.elapsedMs = 0;
    state.configVersion = sConfigVersion;
    state.mountId = player->GetMountID();
    state.mounted = player->IsMounted();
    state.inCombat = player->IsInCombat();
    state.flyingMount = state.mounted && player->HasIncreaseMountedFlightSpeedAura();
    state.enabled = false;
    state.appliedRunRate = player->GetSpeedRate(MOVE_RUN);
    state.appliedFlightRate = player->GetSpeedRate(MOVE_FLIGHT);
    state.initialized = true;
}

bool NeedsReapply(Player* player, SpeedState const& state)
{
    bool const enabled = IsEligiblePlayer(player);
    bool const mounted = player->IsMounted();
    bool const inCombat = player->IsInCombat();
    bool const flyingMount = mounted && player->HasIncreaseMountedFlightSpeedAura();
    uint32 const mountId = player->GetMountID();

    if (!state.initialized)
        return true;

    if (state.enabled != enabled || state.mounted != mounted || state.inCombat != inCombat ||
        state.flyingMount != flyingMount || state.mountId != mountId)
        return true;

    if (state.configVersion != sConfigVersion)
        return true;

    if (std::fabs(player->GetSpeedRate(MOVE_RUN) - state.appliedRunRate) > EPSILON)
        return true;

    if (std::fabs(player->GetSpeedRate(MOVE_FLIGHT) - state.appliedFlightRate) > EPSILON)
        return true;

    return false;
}

void ApplySpeedProfile(Player* player, SpeedState& state)
{
    bool const enabled = IsEligiblePlayer(player);
    bool const mounted = player->IsMounted();
    bool const inCombat = player->IsInCombat();
    bool const flyingMount = mounted && player->HasIncreaseMountedFlightSpeedAura();
    uint32 const mountId = player->GetMountID();

    if (!enabled)
    {
        RestoreBaselineSpeed(player, state);
        return;
    }

    player->UpdateSpeed(MOVE_RUN, false);
    float runRate = player->GetSpeedRate(MOVE_RUN);
    float flightMultiplier = 1.0f;

    if (mounted && !flyingMount)
    {
        float const multiplier = sStarterMountBoostConfig.GetConfigValue<float>(StarterMountBoostConfig::GROUND_MULTIPLIER);
        if (multiplier > 0.0f && std::fabs(multiplier - 1.0f) > EPSILON)
        {
            runRate *= multiplier;
            player->SetSpeed(MOVE_RUN, runRate, true);
        }
    }
    else if (mounted && flyingMount)
    {
        float const bonus = sStarterMountBoostConfig.GetConfigValue<float>(StarterMountBoostConfig::FLYING_BONUS_PERCENT) / 100.0f;
        flightMultiplier += bonus;

        if (flightMultiplier > 0.0f && std::fabs(flightMultiplier - 1.0f) > EPSILON)
        {
            runRate *= flightMultiplier;
            player->SetSpeed(MOVE_RUN, runRate, true);
        }
    }
    else if (!mounted && !inCombat)
    {
        float const multiplier = sStarterMountBoostConfig.GetConfigValue<float>(
            StarterMountBoostConfig::OUT_OF_COMBAT_UNMOUNTED_MULTIPLIER);
        if (multiplier > 0.0f && std::fabs(multiplier - 1.0f) > EPSILON)
        {
            runRate *= multiplier;
            player->SetSpeed(MOVE_RUN, runRate, true);
        }
    }

    player->UpdateSpeed(MOVE_FLIGHT, false);
    float flightRate = player->GetSpeedRate(MOVE_FLIGHT);

    if (flyingMount)
    {
        if (flightMultiplier > 0.0f && std::fabs(flightMultiplier - 1.0f) > EPSILON)
        {
            flightRate *= flightMultiplier;
            player->SetSpeed(MOVE_FLIGHT, flightRate, true);
        }
    }

    state.elapsedMs = 0;
    state.configVersion = sConfigVersion;
    state.mountId = mountId;
    state.mounted = mounted;
    state.inCombat = inCombat;
    state.flyingMount = flyingMount;
    state.enabled = true;
    state.appliedRunRate = player->GetSpeedRate(MOVE_RUN);
    state.appliedFlightRate = player->GetSpeedRate(MOVE_FLIGHT);
    state.initialized = true;
}
} // namespace

class StarterMountBoostPlayerScript : public PlayerScript
{
public:
    StarterMountBoostPlayerScript() : PlayerScript("StarterMountBoostPlayerScript", {
        PLAYERHOOK_ON_FIRST_LOGIN,
        PLAYERHOOK_ON_LOGIN,
        PLAYERHOOK_ON_CREATE,
        PLAYERHOOK_ON_AFTER_UPDATE,
        PLAYERHOOK_ON_LOGOUT,
        PLAYERHOOK_ON_DELETE
    }) { }

    void OnPlayerCreate(Player* player) override
    {
        TeachStarterSpells(player);
    }

    void OnPlayerFirstLogin(Player* player) override
    {
        EnsureStarterSpells(player);
    }

    void OnPlayerLogin(Player* player) override
    {
        EnsureStarterSpells(player);
        sSpeedStates[player->GetGUID().GetCounter()] = SpeedState{};
    }

    void OnPlayerAfterUpdate(Player* player, uint32 diff) override
    {
        if (!player || !player->IsInWorld() || player->IsDuringRemoveFromWorld())
            return;

        SpeedState& state = sSpeedStates[player->GetGUID().GetCounter()];
        state.elapsedMs += diff;

        if (!state.starterGrantResolved)
        {
            EnsureStarterSpells(player);
            state.starterGrantResolved = !NeedsStarterSpellRecovery(player);
        }

        if (state.elapsedMs < CHECK_INTERVAL_MS && !NeedsReapply(player, state))
            return;

        if (NeedsReapply(player, state))
            ApplySpeedProfile(player, state);
        else
            state.elapsedMs = 0;
    }

    void OnPlayerLogout(Player* player) override
    {
        sSpeedStates.erase(player->GetGUID().GetCounter());
    }

    void OnPlayerDelete(ObjectGuid guid, uint32 /*accountId*/) override
    {
        sSpeedStates.erase(guid.GetCounter());
    }
};

class StarterMountBoostWorldScript : public WorldScript
{
public:
    StarterMountBoostWorldScript() : WorldScript("StarterMountBoostWorldScript", {
        WORLDHOOK_ON_BEFORE_CONFIG_LOAD
    }) { }

    void OnBeforeConfigLoad(bool reload) override
    {
        sStarterMountBoostConfig.Initialize(reload);
        ++sConfigVersion;
    }
};

void AddStarterMountBoostScripts()
{
    new StarterMountBoostPlayerScript();
    new StarterMountBoostWorldScript();
}
