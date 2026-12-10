#include <cstdint>

#include "moho.h"
#include "global.h"

/*
 * Tech-tier collision.
 *
 * Moho::func_IsSourceUnit (0x0062EEA0) decides whether a nearby unit is
 * ignored by another unit. It is the shared filter for:
 *   0x00597EC6  Sim::DoCollisionsFor            physical push between units
 *   0x005D397F  CAiSteeringImpl::CheckCollisions steering avoidance
 *   0x00721522  COGrid::UnitIsBlocked           pathfinder / navigator blocking
 *   0x0072192F  SweptPathBlockedByUnit          navigator swept-path blocking
 *
 * Each call site is redirected to TierAwareIsSourceUnit, which keeps the
 * original verdict and additionally ignores the candidate when both units
 * have a tech tier and the tiers differ. Tiers: TECH1, TECH2, TECH3 and
 * EXPERIMENTAL. Units with none of those categories (ACUs, for example) keep
 * the original behaviour against every unit.
 *
 * The tier is read from the blueprint's category strings on every call rather
 * than cached: blueprint addresses are reused between sessions, and a stale
 * cache could give peers different answers and desync the sim.
 */

namespace
{
    constexpr uintptr_t UnitBlueprintOffset = 0x74;      // Unit::GetBlueprint (0x006A8B20)
    constexpr uintptr_t BlueprintCategoriesOffset = 0x60; // REntityBlueprint::Categories

    bool StringEquals(const string &value, const char *text, uint32_t length)
    {
        if (value.strLen != length)
            return false;

        const char *data = value.data();
        for (uint32_t i = 0; i < length; ++i)
        {
            if (data[i] != text[i])
                return false;
        }
        return true;
    }

    int GetUnitTechTier(const void *unit)
    {
        if (!unit)
            return 0;

        const auto blueprint = *reinterpret_cast<const char *const *>(
            reinterpret_cast<uintptr_t>(unit) + UnitBlueprintOffset);
        if (!blueprint)
            return 0;

        const auto &categories = *reinterpret_cast<const vector<string> *>(
            blueprint + BlueprintCategoriesOffset);
        if (!categories.begin)
            return 0;

        int tier = 0;
        for (const string *category = categories.begin; category != categories.end; ++category)
        {
            const uint32_t length = category->strLen;
            if (length == 5)
            {
                if (StringEquals(*category, "TECH1", 5) && tier < 1)
                    tier = 1;
                else if (StringEquals(*category, "TECH2", 5) && tier < 2)
                    tier = 2;
                else if (StringEquals(*category, "TECH3", 5) && tier < 3)
                    tier = 3;
            }
            else if (length == 12 && StringEquals(*category, "EXPERIMENTAL", 12))
            {
                return 4;
            }
        }
        return tier;
    }
}

extern "C" bool __attribute__((cdecl, used)) UnitsInDifferentTechTiers(
    const void *owner,
    const void *candidate) asm("UnitsInDifferentTechTiers");

extern "C" bool __attribute__((cdecl, used)) UnitsInDifferentTechTiers(
    const void *owner,
    const void *candidate)
{
    const int ownerTier = GetUnitTechTier(owner);
    if (ownerTier == 0)
        return false;

    const int candidateTier = GetUnitTechTier(candidate);
    return candidateTier != 0 && candidateTier != ownerTier;
}

// Same register contract as func_IsSourceUnit:
//   ebx = mode, edi = owner Unit*, esi = candidate Unit*; result in al.
// Callers only test al and treat eax/ecx/edx as clobbered.
asm(R"(
.global TierAwareIsSourceUnit
TierAwareIsSourceUnit:
    call 0x0062EEA0
    test al, al
    jnz 1f
    push esi
    push edi
    call UnitsInDifferentTechTiers
    add esp, 8
1:
    ret
)");
