// Private data-driven Asset Studio encounter, included by cheats.cpp for the server tick
// and test command plumbing. Nothing runs unless the user opts in and spawns
// the Warden through this command. Stock monsters and asset IDs are untouched.
namespace AssetStudioEncounter
{
constexpr uint32 kAttackTag = 69776;  // TAG_ACTOR_ANIMATION_NORMAL_ATTACK_01
constexpr float kStartHeight = 6.0f;
struct Encounter {
    std::string actorName = "AssetStudio_BellWarden";
    SNO actor = 910307;
    SNO attack = 910311;
    float damage = .12f;
    float radius = 2.6f;
    float reach = 9.0f;
    uint32 delay = 120;
};
Encounter gEncounter;

enum class ReadResult { Missing, Rejected, Ready };

ReadResult ReadEncounter(Encounter & result)
{
    const char * dir = getenv("D3_SNO_DIR");
    if (!dir || !*dir)
        return ReadResult::Missing;
    const std::string file = std::string(dir) + "/asset_studio_encounter.txt";
    FILE * input = fopen(file.c_str(), "rb");
    if (!input)
        return errno == ENOENT ? ReadResult::Missing : ReadResult::Rejected;
    char data[384];
    const size_t size = fread(data, 1, sizeof(data)-1, input);
    const bool complete = feof(input) && !ferror(input);
    fclose(input);
    if (!complete || memchr(data, 0, size))
        return ReadResult::Rejected;
    data[size] = 0;
    char version[32], actorName[64], extra;
    int actor, attack;
    float damage, radius, reach, delay;
    if (sscanf(data, "%31s %63s %6d %6d %f %f %f %f %c",
               version,actorName,&actor,&attack,&damage,&radius,&reach,&delay,&extra) != 8 ||
        strcmp(version,"D3_ASSET_STUDIO_ENCOUNTER_V1") ||
        strncmp(actorName,"AssetStudio_",12) || strlen(actorName) <= 12 ||
        strspn(actorName,"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_") != strlen(actorName) ||
        actor < 900000 || actor > 999994 || attack != actor+4 ||
        !(damage >= .01f && damage <= .40f && radius >= .25f && radius <= 15.0f &&
          reach >= 1.0f && reach <= 30.0f && delay >= .25f && delay <= 20.0f))
        return ReadResult::Rejected;
    if (SNOFileLookupGUID(ACTOR_SNO,actorName) != actor)
        return ReadResult::Rejected;
    result.actorName = actorName;
    result.actor = actor;
    result.attack = attack;
    result.damage = damage;
    result.radius = radius;
    result.reach = reach;
    result.delay = (uint32)(delay*60.0f+.5f);
    return ReadResult::Ready;
}

struct Trial {
    ACDID caster = ACDID_INVALID;
    ACDID target = ACDID_INVALID;
    WorldPlace impact;
    uint32 started = 0;
    uint32 contact = 0;
    uint32 duration = 0;
    bool resolved = false;
    bool automatic = false;
    uint32 lastStop = 0;
};
Trial gTrial;

bool Enabled()
{
    const char * value = getenv("D3_ASSET_STUDIO");
    if (!value)
        value = getenv("D3_ASSET_STUDIO_WARDEN");
    return value && strcmp(value, "1") == 0;
}

void Stop(ActorCommonData * caster, const char * why)
{
    if (gTrial.duration)
    {
        gTrial.lastStop = GameGetServerTime();
        fprintf(stderr, "warden-slam: %s at tick %u\n", why, gTrial.lastStop);
    }
    gTrial.duration = 0;
    if (caster && caster->snoActor == gEncounter.actor && caster->IsAlive() && !caster->IsCCD())
        AnimPlayerPlayIdle(*caster);
}

void Command(const char * arg, ActorCommonData & hero);

void Update(ActorCommonData & hero)
{
    if (gTrial.caster == ACDID_INVALID)
        return;
    ActorCommonData * caster = ACDTryToGet(gTrial.caster);
    if (!gTrial.duration)
    {
        if (gTrial.automatic && caster && caster->snoActor == gEncounter.actor && caster->IsAlive() &&
            GameGetServerTime() - gTrial.lastStop >= gEncounter.delay)
        {
            gTrial.lastStop = GameGetServerTime();
            const Vector3D delta = hero.GetPlace().wp - caster->GetPlace().wp;
            if (delta.x*delta.x + delta.y*delta.y <= gEncounter.reach*gEncounter.reach &&
                fabsf(delta.z) < kStartHeight)
                Command("slam", hero);
        }
        return;
    }
    if (!caster || caster->snoActor != gEncounter.actor || !caster->IsAlive() || caster->IsCCD() ||
        hero.id != gTrial.target || !hero.IsAlive() ||
        caster->GetPlace().idSWorld != gTrial.impact.idSWorld ||
        hero.GetPlace().idSWorld != gTrial.impact.idSWorld)
    {
        Stop(caster,"interrupted");
        return;
    }
    const uint32 now = GameGetServerTime();
    const uint32 elapsed = now - gTrial.started;
    if (!gTrial.resolved && elapsed >= gTrial.contact)
    {
        gTrial.resolved = true;
        const Vector3D delta = hero.GetPlace().wp - gTrial.impact.wp;
        const float before = hero.AttributesGetFloat(ATTRIBUTE_HITPOINTS_CUR);
        // The footprint is fixed when the bell winds up. Leaving the circle
        // before contact avoids all damage; we do not re-aim on the impact tick.
        const bool inRange = delta.x * delta.x + delta.y * delta.y <= gEncounter.radius * gEncounter.radius &&
                             fabsf(delta.z) < 3.0f;
        if (inRange)
        {
            PowerAPIDamage damage;
            PowerHelper_DamageInit(damage, POWERID_INVALID, hero.id);
            damage.idACDMainActor = damage.idACDSource = caster->id;
            damage.bPhysical = TRUE;
            damage.bTriggersHitProcs = FALSE;
            float amounts[NUM_DAMAGE_TYPES] = {};
            amounts[DAMAGE_TYPE_PHYSICAL] =
                gEncounter.damage * hero.AttributesGetFloat(ATTRIBUTE_HITPOINTS_MAX_TOTAL);
            PowerHelper_DamageAdd(damage, ATTRIBUTE_HITPOINTS_CUR, -amounts[DAMAGE_TYPE_PHYSICAL], 0);
            PowerAPI_DoDamage(damage, FALSE, amounts);
            damage.listDamage.RemoveAll();
        }
        fprintf(stderr, "warden-slam: %s tick %u elapsed %u HP %.2f -> %.2f\n",
                inRange ? "contact" : "dodge", now, elapsed, before,
                hero.AttributesGetFloat(ATTRIBUTE_HITPOINTS_CUR));
    }
    if (elapsed >= gTrial.duration)
        Stop(caster,"recovered");
}

void Command(const char * arg, ActorCommonData & hero)
{
    if (!Enabled())
        return;
    ActorCommonData * caster = gTrial.caster == ACDID_INVALID ? nullptr : ACDTryToGet(gTrial.caster);
    if (strcmp(arg,"spawn") == 0)
    {
        if (caster && caster->snoActor == gEncounter.actor && caster->IsAlive())
        {
            Say("Asset Studio actor already present");
            return;
        }
        Encounter profile;
        const auto read = ReadEncounter(profile);
        if (read == ReadResult::Rejected || (read == ReadResult::Missing &&
            SNOFileLookupGUID(ACTOR_SNO, profile.actorName.c_str()) != profile.actor))
        {
            Say("No valid Asset Studio encounter in D3_SNO_DIR");
            return;
        }
        gEncounter = profile;
        gTrial = Trial{};
        Vector3D point = hero.GetPlace().wp;
        point.x += 5.0f;
        point.y -= 3.0f;
        gTrial.caster = Spawn(hero, gEncounter.actorName.c_str(), "normal", (Team)15, 0.0f, &point);
        if (gTrial.caster != ACDID_INVALID)
        {
            fprintf(stderr, "asset-studio: encounter %s actor %d attack %d\n",
                    gEncounter.actorName.c_str(), gEncounter.actor, gEncounter.attack);
            ActorEnableAI(gTrial.caster, FALSE);
        }  // Replace donor wandering only for this fixture.
        return;
    }
    if (!caster || caster->snoActor != gEncounter.actor || !caster->IsAlive())
    {
        Say("No live Asset Studio actor in the encounter");
        return;
    }
    if (strcmp(arg,"auto") == 0 || strcmp(arg,"hold") == 0)
    {
        gTrial.automatic = strcmp(arg,"auto") == 0;
        Say(gTrial.automatic ? "Warden guards this spot" : "Warden awaits a test command");
        return;
    }
    if (strcmp(arg,"cancel") == 0)
    {
        if (!gTrial.resolved)
            Stop(caster,"cancelled");
        return;
    }
    if (strcmp(arg,"slam") != 0 || gTrial.duration || caster->IsCCD() || !hero.IsAlive() ||
        hero.GetPlace().idSWorld != caster->GetPlace().idSWorld)
        return;
    const Vector3D line = hero.GetPlace().wp - caster->GetPlace().wp;
    const float distance = sqrtf(line.x * line.x + line.y * line.y);
    if (distance < .1f || distance > gEncounter.reach || fabsf(line.z) >= kStartHeight)
    {
        fprintf(stderr, "warden-slam: outside cast range (%.2f planar, %.2f vertical)\n", distance, line.z);
        Say("Step into bell-slam range");
        return;
    }
    // Require the specific authored clip to resolve, not a stock fallback.
    AnimationTiming timing{};
    if (!AnimPlayerGetAnimationTiming(*caster, kAttackTag, ANIM_USE_ANIM_LENGTH, 1.0f, timing) ||
        timing.tAnimSpec[0].snoAnim != gEncounter.attack || timing.dwExecuteTime[0] == 0 ||
        timing.dwExecuteTime[0] >= timing.dwCycleTime || timing.dwCycleTime > 600)
    {
        Say("Bell slam animation is missing");
        return;
    }
    caster->SetFacing(hero.GetPlace(), TRUE);
    const uint32 duration = AnimPlayerPlayAnimationsWithTiming(
        *caster, &timing, 1, FALSE, ANIM_REASON_POWER, FALSE, FALSE);
    if (!duration || duration > 600)
        return;
    gTrial.target = hero.id;
    gTrial.started = GameGetServerTime();
    gTrial.duration = duration;
    gTrial.contact = timing.dwExecuteTime[0];
    gTrial.resolved = false;
    gTrial.impact = hero.GetPlace();
    fprintf(stderr, "warden-slam: windup tick %u contact +%u recovery +%u HP %.2f\n",
            gTrial.started, gTrial.contact, gTrial.duration,
            hero.AttributesGetFloat(ATTRIBUTE_HITPOINTS_CUR));
    Say(gEncounter.actorName + " winds up");
}
}  // namespace AssetStudioEncounter
