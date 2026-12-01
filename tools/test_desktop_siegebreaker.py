#!/usr/bin/env python3
"""Exercise the actual generated desktop grab-to-bite function with synthetic actors."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


class Siegebreaker(unittest.TestCase):
    def test_failed_summon_does_not_touch_the_target(self):
        root = os.environ.get("D3_PATCHED_DECOMP_DIR")
        cc = shutil.which("c++")
        if not root or not cc:
            self.skipTest("requires a host C++ compiler and D3_PATCHED_DECOMP_DIR")
        scripted = (Path(root) / "X/Server/Powers/SpellEffect.cpp").read_text()
        begin = scripted.index("static void sSpellEffect_SiegebreakerDemon_GrabToBite(")
        end = scripted.index("\n}", begin) + 2
        fixture = r'''
#include <cassert>
#include <cstring>
#define FALSE false
#define TRUE true
using SNO = int;
using ACDID = int;
using ActorID = int;
using PowerID = int;
using WeaponClass = int;
enum { SNO_NONE = -1, ACDID_INVALID = -1, GLOBALSNO_MONSTER_WIZARD_MIRROR_IMAGE = 0,
       ATTRIBUTE_LEVEL, ATTRIBUTE_CURRENT_WEAPONCLASS, ATTRIBUTE_DROPS_NO_LOOT,
       ATTRIBUTE_GRANTS_NO_XP, ATTRIBUTE_ATTACHMENT_HANDLED_BY_CLIENT,
       ATTRIBUTE_DELETED_ON_SERVER, ATTRIBUTE_HIDDEN, ATTRIBUTE_IMMOBOLIZED,
       ACTORADD_EVEN_WHEN_STUCK = 0, ACTORADD_DONT_PERTURB, ACTORADD_DONT_SEARCH_FOR_LOCATION,
       TEAM_INVALID, PETTYPE_WIZARDMIRRORIMAGE };
struct ActorCommonData {
    int tLocation, swappedTo;
    bool attached;
    int AttributesGetInt(int) const { return 2; }
    void AttributesSetInt(int, int) {}
    int GetOrientation() const { return 0; }
    int GetWeaponClassForAnim(void*) const { return 0; }
    int GetActorSNO() const { return 80; }
    int GetScale() const { return 1; }
    bool HasAttachedACD() const { return attached; }
    void AttachACD(ActorCommonData &) { attached = true; }
    void ChangeActor(int actor) { swappedTo = actor; }
} owner{}, target{}, clone{};
int actorSno, targetId, summonResult, summons, buffs, pets;
ActorCommonData *PowerGetOwner(PowerID) { return &owner; }
void PowerHelper_DoFirstTimeCosts(PowerID, bool) {}
ACDID PowerGetTargetACD(PowerID) { return targetId; }
SNO GlobalSNOGet(int) { return actorSno; }
ActorCommonData *ACDTryToGet(ACDID id) {
    return id == 10 ? &target : id == 11 ? &clone : nullptr;
}
struct NavPlace { int tNavMeshHandle, tPlace; };
void ACDGetNavMeshHandleWithPlace(ActorCommonData &, int &handle, int &place) { handle = place = 1; }
struct PowerAPISummonActor {
    int idPower, snoActor, nActorLevel, idACDCorpse, dwAddFlags, placeSummonLocation,
        qOrientation, eTeamOverride;
};
void SigmaMemoryClear(void *p, unsigned long n) { std::memset(p, 0, n); }
ACDID PowerAPI_SummonActor(const PowerAPISummonActor &s) {
    assert(s.snoActor == 22);
    ++summons;
    return summonResult;
}
void ActorLocationSetScale(int &, int) {}
void SPlayerAddPet(ACDID, int, ACDID, bool, int, void*) { ++pets; }
void VisualInventoryCopy(ACDID, ACDID) {}
struct PowerAPIBuffStartData {
    explicit PowerAPIBuffStartData(PowerID) {}
    bool bRemoveOnDeath, bPositiveEffect, bInfinite;
    int idFastAttrib = 0;
};
void FastAttribSetValueInt(int, int, int) {}
void PowerAPI_BuffAddToACD(PowerAPIBuffStartData &, ActorCommonData &) { ++buffs; }
int ACDGetOwner(ACDID id) { return id; }
void BrainUpCallOnPowerStop(ActorID, PowerID, bool) {}
'''
        cases = r'''
int main() {
    actorSno = SNO_NONE; targetId = 10; summonResult = 11;
    sSpellEffect_SiegebreakerDemon_GrabToBite(1, nullptr);
    assert(!summons && !pets && !buffs && !owner.attached);
    actorSno = 22; targetId = 20;
    sSpellEffect_SiegebreakerDemon_GrabToBite(1, nullptr);
    assert(!summons && !pets && !buffs && !owner.attached);
    targetId = 10; summonResult = ACDID_INVALID;
    sSpellEffect_SiegebreakerDemon_GrabToBite(1, nullptr);
    assert(summons == 1 && !pets && !buffs && !owner.attached);
    summonResult = 11;
    sSpellEffect_SiegebreakerDemon_GrabToBite(1, nullptr);
    assert(summons == 2 && pets == 1 && buffs == 1 && owner.attached);
    assert(clone.swappedTo == target.GetActorSNO());
}
'''
        with tempfile.TemporaryDirectory() as temp:
            src, exe = Path(temp) / "grab.cpp", Path(temp) / "test"
            src.write_text(fixture + scripted[begin:end] + cases)
            subprocess.run([cc, "-std=c++11", str(src), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)
