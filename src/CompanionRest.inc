/// Quick rest recovery (CompanionQuestSync.ManaRegenPercent).
///
/// A companion that runs low on mana sits down and drinks through Playerbots'
/// food action. With the food cheat on it gets Graccu's Mince Meat Fruitcake
/// (5% health and mana per second, up to 20 s) and its AI stays blocked for
/// the whole computed wait, so the player watches it sit long after a pull.
/// With this option set the module tops up a resting companion's mana itself,
/// once a second, and when both pools are full stands it up and clears the
/// leftover wait so it resumes at once instead of sitting out the timer.
///
/// Only bound companions of an online owner are touched: never in combat
/// (either side), never in a battleground, on a taxi, being teleported or in
/// a vehicle, never while casting or moving, and only for a body whose active
/// power is mana (a druid in cat or bear form keeps the game's own rules).

/// True while a seated food or drink buff is running: a playerbots cheat drink
/// (Graccu's Mince Meat Fruitcake) or an ordinary drink/eat aura, all of which
/// carry AURA_INTERRUPT_FLAG_NOT_SEATED. Used to tell a real rest apart from a
/// companion merely mirroring an owner who sat down.
bool HasRestAura(Player* bot)
{
    static AuraType const kRestAuras[] = {
        SPELL_AURA_OBS_MOD_POWER, SPELL_AURA_MOD_POWER_REGEN,
        SPELL_AURA_OBS_MOD_HEALTH, SPELL_AURA_MOD_REGEN
    };

    for (AuraType const type : kRestAuras)
    {
        for (AuraEffect const* effect : bot->GetAuraEffectsByType(type))
        {
            if (effect && effect->GetSpellInfo() &&
                (effect->GetSpellInfo()->AuraInterruptFlags & AURA_INTERRUPT_FLAG_NOT_SEATED))
                return true;
        }
    }

    return false;
}

/// End a finished rest: stand the companion and drop the wait the drink action
/// armed for the rest of its duration. Only a body that is actually seated on a
/// food/drink aura is touched, so a companion mirroring the owner's own sit is
/// left alone (it has no rest aura and would otherwise flicker up and down).
void EndCompanionRest(Player* bot)
{
    if (!bot || !bot->IsSitState() || bot->GetHealth() < bot->GetMaxHealth())
        return;

    if (!HasRestAura(bot))
        return;

    bot->SetStandState(UNIT_STAND_STATE_STAND);

    if (PlayerbotAI* ai = GET_PLAYERBOT_AI(bot))
        ai->ResetActionDuration();

    if (g_cfg.debug >= 2)
        LOG_INFO("server.loading", "[CompanionQuestSync] quick rest: {} is full and up again.", bot->GetName());
}

/// One-second tick for ManaRegenPercent: restores that percentage of the
/// companion's maximum mana per tick while it sits or stands still out of
/// combat, and ends the rest as soon as mana and health are both full.
void UpdateRestRecovery()
{
    if (!g_cfg.enable || !g_tableReady || g_cfg.manaRegenPercent == 0)
        return;

    for (auto const& pair : sWorldSessionMgr->GetAllSessions())
    {
        WorldSession* session = pair.second;
        if (!session || IsBotSession(session))
            continue;

        Player* owner = session->GetPlayer();
        if (!owner || !owner->IsInWorld() || !owner->IsAlive() || owner->IsInCombat() || owner->InBattleground())
            continue;

        std::vector<uint32> bots;
        if (!FindCompanions(owner->GetGUID().GetCounter(), bots))
            continue;

        for (uint32 const botGuid : bots)
        {
            Player* bot = FindCompanionPlayer(botGuid);
            if (!bot || !bot->IsInWorld() || !IsControlledCompanion(bot, owner))
                continue;

            if (!bot->IsAlive() || bot->IsInCombat() || bot->getPowerType() != POWER_MANA)
                continue;

            if (bot->InBattleground() || IsOnTaxi(bot) || bot->IsBeingTeleported() || bot->GetVehicle())
                continue;

            if (bot->IsNonMeleeSpellCast(false))
                continue;

            // Resting only: seated for a drink/eat, or standing still beside the
            // owner. A companion running along with its owner - or left behind - is
            // left alone.
            bool const seated = bot->IsSitState();
            bool const nearOwner = bot->GetMapId() == owner->GetMapId() && bot->IsWithinDistInMap(owner, 40.0f);
            if (!seated && (bot->isMoving() || !nearOwner))
                continue;

            uint32 const maxMana = bot->GetMaxPower(POWER_MANA);
            uint32 const mana = bot->GetPower(POWER_MANA);

            if (maxMana == 0)
                continue;

            if (mana >= maxMana)
            {
                EndCompanionRest(bot);
                continue;
            }

            uint64 const step = (static_cast<uint64>(maxMana) * g_cfg.manaRegenPercent + 99) / 100;
            uint32 const gain = static_cast<uint32>(std::max<uint64>(1, step));
            uint32 const next = std::min(maxMana, mana + gain);
            bot->SetPower(POWER_MANA, next);

            if (next >= maxMana)
                EndCompanionRest(bot);
        }
    }
}
