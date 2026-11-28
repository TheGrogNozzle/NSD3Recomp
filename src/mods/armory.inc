// The armory part of the Cheats mod, included into cheats.cpp's anonymous namespace. The
// Mods page's Armory tab designs loadouts; "armory <1-5> [equip]" in commands.txt fills that
// armory slot of the hero in game from <save>/cheats/armory/<n>.txt, creating the gear, gems
// and potion it names (into the stash, the potion into the backpack) unless the hero
// already owns them, and with "equip" puts the loadout on at once, as the armory's Equip
// button does. The game lists what the page offers in <save>/cheats/armory.json and the
// hero's own loadouts in <save>/cheats/loadouts.json.
//
// A loadout file has one setting per line:
//   class <0-6>                     the class it was made for (PlayerClass)
//   name <text>                     the armory slot's name
//   icon <n>                        the armory slot's tab icon
//   quality normal|ancient|primal   how new gear rolls
//   gemrank <n>                     the rank new legendary gems are raised to
//   slot <1-13> <item> [gem]...     a body slot (SLOT_PLAYER_HEAD...NECK) and its gems
//   potion <item>
//   skill <0-5> <power> <rune>      rune -1 for none, 0-4 for A-E
//   passive <0-3> <power>
//   cube <0-3> <item>               the Kanai's Cube power taken from that item
//
// Loadouts are kept as the armory keeps them, in Player::tLoadouts (LoadoutSavedData),
// so they are saved with the hero; the Equip path is the game's (SPlayerLoadout_Equip),
// which moves the gear and gems and sets the skills, passives and cube powers.

const int kArmorySlots = 5;   // the server takes loadouts 0-4 (CMSG_LOADOUT_*)
const int kMaxGemRank = 150;
const char * const kClassNames[7] = {"Demon Hunter", "Barbarian", "Wizard", "Witch Doctor", "Monk", "Crusader", "Necromancer"};

std::string PowerName(SNO snoPower)
{
    return StringListFetch(GlobalSNOGet(GLOBALSNO_STRINGLIST_POWERS), PowerGetNameLabel(snoPower).str()).str();
}

std::string SNOName(SNO snoPower)
{
    return snoPower == SNO_NONE || snoPower == INVALID_SNO ? "" : SNOToString(POWER_SNO, snoPower, FALSE).str();
}

std::string GBName(GBID gbid)
{
    return gbid == GBID_NONE || gbid == INVALID_GBID ? "" : GBIDToString(gbid, GB_ITEMS, FALSE).str();
}

bool Valid(GBID gbid)
{
    return gbid != GBID_NONE && gbid != INVALID_GBID;
}

// The class's skill kit: its active skills with their runes, and its passives.
std::string ClassJson(PlayerClass eClass)
{
    std::string text = "    {\"id\": " + std::to_string(eClass) + ", \"name\": " + Json(kClassNames[eClass]);
    SNO snoKit = SNO_NONE;
    const GameBalanceDefinition * pdefHeros;
    if (const HeroData * pHero = (const HeroData *)GBLockR(GBHandle(GB_HEROS, PlayerClassToGBID(eClass)), pdefHeros, TRUE))
    {
        snoKit = pHero->arSkillKit[0];
        GBUnlockR(pdefHeros);
    }
    std::string skills, passives;
    if (snoKit != SNO_NONE && snoKit != INVALID_SNO)
    {
        ScopedSkillKitDefinitionLockR pdefKit(snoKit);
        if (pdefKit != NULL)
        {
            int nSkills = pdefKit->serActiveSkillEntries.dwSize / sizeof(ActiveSkillEntry);
            for (int i = 0; i < nSkills; i++)
            {
                const ActiveSkillEntry & tEntry = pdefKit->arActiveSkillEntries[i];
                std::string runes;
                for (int r = 0; r < 5; r++)
                {
                    runes += std::string(r ? ", " : "") + Json(PowerGetRuneName(tEntry.snoPower, (RuneType)r).str());
                }
                skills += std::string(skills.empty() ? "" : ",\n") + "        {\"power\": " + Json(SNOName(tEntry.snoPower).c_str()) +
                          ", \"name\": " + Json(PowerName(tEntry.snoPower).c_str()) + ", \"category\": " + std::to_string(tEntry.eCategory) +
                          ", \"level\": " + std::to_string(tEntry.nMasteryReq) + ", \"runes\": [" + runes + "]}";
            }
            int nTraits = pdefKit->serTraitEntries.dwSize / sizeof(TraitEntry);
            for (int i = 0; i < nTraits; i++)
            {
                const TraitEntry & tEntry = pdefKit->arTraitEntries[i];
                if (tEntry.fHide)
                {
                    continue;
                }
                passives += std::string(passives.empty() ? "" : ",\n") + "        {\"power\": " + Json(SNOName(tEntry.snoPower).c_str()) +
                            ", \"name\": " + Json(PowerName(tEntry.snoPower).c_str()) + ", \"level\": " + std::to_string(tEntry.nMasteryReq) + "}";
            }
        }
    }
    return text + ",\n      \"skills\": [\n" + skills + "\n      ],\n      \"passives\": [\n" + passives + "\n      ]}";
}

// Everything the page offers: each class's skills, the gear by body slot and class, gems,
// potions and Kanai's Cube powers.
void WriteArmoryList()
{
    std::string classes;
    for (int c = 0; c < 7; c++)
    {
        classes += ClassJson((PlayerClass)c) + (c < 6 ? ",\n" : "\n");
    }
    GBHandleList listItems(GBGetHandlePool());
    GBEnumerate(GB_ITEMS, listItems);
    std::string gear, gems, potions, cube;
    int nGear = 0;
    for (POS pos = listItems.GetHeadPosition(); pos;)
    {
        GBID gbid = listItems.GetNext(pos).gbid;
        ScopedItemDefinitionLockR pdefItem(gbid);
        if (pdefItem == NULL)
        {
            continue;
        }
        std::string name = Json(GBName(gbid).c_str()), display = Json(ItemGetDisplayName(gbid).str());
        bool drops = pdefItem->nLegendaryDropWeight > 0;
        if (ItemHasLabel(gbid, ITL_SOCKETABLE) && (ItemIsGem(gbid) || ItemIsJewel(gbid)))
        {
            gems += std::string(gems.empty() ? "" : ",\n") + "    {\"name\": " + name + ", \"display\": " + display +
                    ", \"legendary\": " + (ItemIsJewel(gbid) ? "true" : "false") + "}";
            continue;
        }
        if (ItemHasLabel(gbid, ITL_HEALTHPOTION))
        {
            potions += std::string(potions.empty() ? "" : ",\n") + "    {\"name\": " + name + ", \"display\": " + display + "}";
            continue;
        }
        if (!ItemIsEquippable(gbid))
        {
            continue;
        }
        int nSlots = 0;
        for (int s = SLOT_PLAYER_HEAD; s <= SLOT_PLAYER_NECK; s++)
        {
            if (ACDInventoryItemAllowedInThisSlotType(gbid, s))
            {
                nSlots |= 1 << s;
            }
        }
        if (!nSlots)
        {
            continue;
        }
        int nClasses = 0;
        for (int c = 0; c < 7; c++)
        {
            if (ItemMeetsOwnerClassRestrictions(gbid, (PlayerClass)c, FALSE))
            {
                nClasses |= 1 << c;
            }
        }
        gear += std::string(nGear++ ? ",\n" : "") + "    {\"name\": " + name + ", \"display\": " + display +
                ", \"slots\": " + std::to_string(nSlots) + ", \"classes\": " + std::to_string(nClasses) +
                ", \"sockets\": " + std::to_string(ItemGetMaxNumberOfSocketsFromGBID(gbid)) +
                ", \"rarity\": " + Json(Valid(pdefItem->gbidSet) ? "set" : ItemIsLegendary(gbid) ? "legendary" : "") +
                ", \"drops\": " + (drops ? "true" : "false") + "}";
        if (ItemCanExtractLegendaryPower(gbid))
        {
            cube += std::string(cube.empty() ? "" : ",\n") + "    {\"name\": " + name + ", \"display\": " + display +
                    ", \"slot\": " + std::to_string(ItemGetLegendaryPowerSlot(gbid)) + ", \"classes\": " + std::to_string(nClasses) + "}";
        }
    }
    WriteFile(Folder() + "/armory.json", "{\n  \"classes\": [\n" + classes + "  ],\n  \"gear\": [\n" + gear + "\n  ],\n  \"gems\": [\n" +
                                             gems + "\n  ],\n  \"potions\": [\n" + potions + "\n  ],\n  \"cube\": [\n" + cube + "\n  ]\n}\n");
    Say("listed " + std::to_string(nGear) + " pieces of gear for the armory");
}

// The hero's armory, in the page's terms, so the page can show and copy it.
void WriteLoadouts(Player & tPlayer, ActorCommonData & tACD)
{
    std::string text = "{\n  \"hero\": " + Json(tPlayer.usHeroName) + ",\n  \"class\": " + std::to_string(PlayerGetPlayerClass(&tACD)) +
                       ",\n  \"level\": " + std::to_string(Level(tACD)) + ",\n  \"updated\": " + std::to_string((long long)time(NULL)) +
                       ",\n  \"loadouts\": [\n";
    for (int n = 0; n < kArmorySlots; n++)
    {
        const LoadoutSavedData & tLoadout = tPlayer.tLoadouts[n];
        text += "    {\"empty\": " + std::string(tLoadout.bEmpty ? "true" : "false") + ", \"name\": " + Json(tLoadout.usName) +
                ", \"icon\": " + std::to_string(tLoadout.nTabIcon) + ", \"slots\": {";
        bool first = true;
        for (int i = 0; i < NUM_PLAYER_BODYSLOTS && !tLoadout.bEmpty; i++)
        {
            const ActorCommonData * ptItem = ACDTryToGet(ACDFromANN(tLoadout.tEquipment[i].annItem));
            if (!ptItem)
            {
                continue;
            }
            std::string gems;
            for (int g = 0; g < tLoadout.tEquipment[i].nSocketsCount && g < 3; g++)
            {
                gems += std::string(g ? ", " : "") + Json(GBName(tLoadout.tEquipment[i].gbidSockets[g]).c_str());
            }
            text += std::string(first ? "" : ", ") + "\"" + std::to_string(i + SLOT_PLAYER_BODYSLOT_START) + "\": {\"item\": " +
                    Json(GBName(ptItem->hGB.gbid).c_str()) + ", \"rank\": " + std::to_string(ItemGetAncientRank(*ptItem)) + ", \"gems\": [" + gems + "]}";
            first = false;
        }
        std::string skills, passives, cube;
        for (int i = 0; i < 6; i++)
        {
            skills += std::string(i ? ", " : "") + "[" + Json(SNOName(tLoadout.tActiveSkills[i].snoPower).c_str()) + ", " +
                      std::to_string(tLoadout.tActiveSkills[i].eRune) + "]";
        }
        for (int i = 0; i < 4; i++)
        {
            passives += std::string(i ? ", " : "") + Json(SNOName(tLoadout.snoTraits[i]).c_str());
            cube += std::string(i ? ", " : "") + Json(GBName(tLoadout.gbidLegendaryPowers[i]).c_str());
        }
        text += "}, \"potion\": " + Json(GBName(tLoadout.tEquippedPotion.gbidPotion).c_str()) + ", \"skills\": [" + skills +
                "], \"passives\": [" + passives + "], \"cube\": [" + cube + "]}" + (n + 1 < kArmorySlots ? ",\n" : "\n");
    }
    WriteFile(Folder() + "/loadouts.json", text + "  ]\n}\n");
}

struct ArmoryOwned
{
    GBID gbid;
    AncientRank eRank;
    const std::vector<ACDID> * ptTaken;
    ACDID idFound;
    uint64 nCount;    // the stack counts of everything with that GBID
};

void ArmoryFindCallback(ACDID idACD, InventorySlotType, void * pUserData)
{
    ArmoryOwned & tData = *(ArmoryOwned *)pUserData;
    const ActorCommonData * ptACD = ACDTryToGet(idACD);
    if (!ptACD || ptACD->hGB.gbid != tData.gbid)
    {
        return;
    }
    tData.nCount += ptACD->GetStackCount();
    if (tData.idFound == ACDID_INVALID && ItemGetAncientRank(*ptACD) >= tData.eRank && ItemGetAncientRank(*ptACD) <= ANCIENT_RANK_MAX &&
        (!tData.ptTaken || std::find(tData.ptTaken->begin(), tData.ptTaken->end(), idACD) == tData.ptTaken->end()))
    {
        tData.idFound = idACD;
    }
}

// The hero's own copy of an item, worn, in the backpack or in the stash, at least as good
// as asked for and not already used for another slot of this loadout.
ArmoryOwned ArmoryFind(ActorCommonData & tACDPlayer, GBID gbid, AncientRank eRank, const std::vector<ACDID> * ptTaken, bool bWorn)
{
    ArmoryOwned tData = {gbid, eRank, ptTaken, ACDID_INVALID, 0};
    for (int s = SLOT_PLAYER_HEAD; s <= SLOT_PLAYER_NECK && bWorn; s++)
    {
        ACDInventoryIterateItems(tACDPlayer, s, ACDII_IGNORE_SOCKET_SLOTS, ArmoryFindCallback, &tData);
    }
    ACDInventoryIterateItems(tACDPlayer, SLOT_PLAYER_BACKPACK, ACDII_IGNORE_SOCKET_SLOTS, ArmoryFindCallback, &tData);
    ACDInventoryIterateItems(tACDPlayer, SLOT_PLAYER_SHARED_STASH, ACDII_IGNORE_SOCKET_SLOTS, ArmoryFindCallback, &tData);
    return tData;
}

// A new item, made as the quest scripts make their rewards (sCreateItemInInventory in
// X/Server/LuaScript/ScriptUtil.cpp), with the ancient rank asked for.
ACDID ArmoryCreate(ActorCommonData & tACDPlayer, GBID gbid, AncientRank eRank, uint64 nStack, bool bStash)
{
    LootSpecifier tSpecifier;
    tSpecifier.hGBItem.Set(GB_ITEMS, gbid);
    tSpecifier.snoActorForFlippy = GameBalanceGetActorSNO(tSpecifier.hGBItem);
    tSpecifier.nGoldAmount = 10;
    tSpecifier.fAutoIdentify = TRUE;
    tSpecifier.nAffixLevel = Level(tACDPlayer);
    LootDetermineInherentAffixes(tSpecifier);
    tSpecifier.eIQL = ItemDetermineQualityLevel("Mods armory", tSpecifier, tSpecifier.nNumAffixes);
    tSpecifier.nLegendaryItemLevel = tSpecifier.nAffixLevel;
    tSpecifier.eAncientRank = eRank;
    if (nStack > 1)
    {
        tSpecifier.uDesiredStackCount = nStack;
    }
    ACDID idItem = LootCreateItem(tSpecifier, cgplaceNull, NULL);
    ActorCommonData * ptItem = ACDTryToGet(idItem);
    if (!ptItem)
    {
        return ACDID_INVALID;
    }
    ACDID idStack = ACDID_INVALID;
    SACDInventoryPickupOrSpillOntoGround(tACDPlayer, *ptItem, bStash, &idStack, FALSE);
    return idStack != ACDID_INVALID ? idStack : idItem;
}

// Enough sockets for the gems asked for, as a Ramaladni's Gift gives them
// (SItemConsumableAddSockets): the item is remade with every socket it can have.
ACDID ArmorySockets(ActorCommonData & tItem, Player & tPlayer, int nWanted)
{
    if (tItem.AttributesGetInt(ATTRIBUTE_SOCKETS) >= nWanted || ItemGetMaxNumberOfSocketsFromGBID(tItem.hGB.gbid) <= tItem.AttributesGetInt(ATTRIBUTE_SOCKETS))
    {
        return tItem.id;
    }
    FastAttribSetValueInt(tItem.AttributesGetAttributeGroup(), ATTRIBUTE_CONSUMABLE_ADD_SOCKETS, TRUE);
    D3::Items::Generator tGenerator;
    ItemGeneratorPopulateFromACDID(tItem, tGenerator, TRUE);
    ACDID idNew = SItemPlayerReplace(tItem, tGenerator, tPlayer, FALSE);
    return idNew != ACDID_INVALID ? idNew : tItem.id;
}

bool InStashOrBag(ACDID idItem, ACDID idPlayer)
{
    const ActorCommonData * ptItem = ACDTryToGet(idItem);
    return ptItem && PlayerLoadoutItemIsInValidInventorySlot(*ptItem, idPlayer);
}

struct ArmorySlot
{
    GBID gbidItem = GBID_NONE;
    std::vector<GBID> gems;
};

void ApplyLoadout(Player & tPlayer, ActorCommonData & tACD, int nSlot, bool bEquip)
{
    if (nSlot < 1 || nSlot > kArmorySlots)
    {
        Say("armory: the slot must be 1 to " + std::to_string(kArmorySlots));
        return;
    }
    std::string path = Folder() + "/armory/" + std::to_string(nSlot) + ".txt";
    FILE * file = fopen(path.c_str(), "rb");
    if (!file)
    {
        Say("armory: the page has not sent loadout " + std::to_string(nSlot));
        return;
    }
    int nClass = -1, nIcon = -1, nGemRank = 0;
    AncientRank eRank = ANCIENT_RANK_NONE;
    std::string name, problems;
    ArmorySlot arSlots[NUM_PLAYER_BODYSLOTS];
    GBID gbidPotion = GBID_NONE;
    LoadoutSkillData arSkills[6];
    SNO arPassives[4];
    GBID arCube[4];
    for (int i = 0; i < 6; i++)
    {
        arSkills[i].snoPower = SNO_NONE;
        arSkills[i].eRune = -1;
    }
    for (int i = 0; i < 4; i++)
    {
        arPassives[i] = SNO_NONE;
        arCube[i] = GBID_NONE;
    }
    auto Item = [&](const char * szName) -> GBID {
        GBID gbid = StringToGBID(szName);
        if (!Valid(gbid) || !GBIDExists(GBHandle(GB_ITEMS, gbid)))
        {
            problems += std::string(problems.empty() ? "" : ", ") + "no item " + szName;
            return GBID_NONE;
        }
        return gbid;
    };
    auto Power = [&](const char * szName) -> SNO {
        SNO sno = SNOFileLookupGUID(POWER_SNO, szName);
        if (sno == SNO_NONE || sno == INVALID_SNO)
        {
            problems += std::string(problems.empty() ? "" : ", ") + "no power " + szName;
            return SNO_NONE;
        }
        return sno;
    };
    char szLine[512];
    while (fgets(szLine, sizeof szLine, file))
    {
        szLine[strcspn(szLine, "\r\n")] = 0;
        char szA[128] = {}, szB[128] = {}, szC[128] = {}, szD[128] = {};
        int n = 0, r = -1;
        if (strncmp(szLine, "name ", 5) == 0)
            name = szLine + 5;
        else if (sscanf(szLine, "class %d", &n) == 1)
            nClass = n;
        else if (sscanf(szLine, "icon %d", &n) == 1)
            nIcon = std::max(0, n);
        else if (sscanf(szLine, "gemrank %d", &n) == 1)
            nGemRank = std::max(0, std::min(n, kMaxGemRank));
        else if (sscanf(szLine, "quality %127s", szA) == 1)
            eRank = strcmp(szA, "primal") == 0 ? ANCIENT_RANK_PRIMAL_ANCIENT : strcmp(szA, "ancient") == 0 ? ANCIENT_RANK_ANCIENT : ANCIENT_RANK_NONE;
        else if (sscanf(szLine, "slot %d %127s %127s %127s %127s", &n, szA, szB, szC, szD) >= 2 && n >= SLOT_PLAYER_HEAD && n <= SLOT_PLAYER_NECK)
        {
            ArmorySlot & tSlot = arSlots[n - SLOT_PLAYER_BODYSLOT_START];
            tSlot.gbidItem = Item(szA);
            if (Valid(tSlot.gbidItem) && !ACDInventoryItemAllowedInThisSlotType(tSlot.gbidItem, n))
            {
                problems += std::string(problems.empty() ? "" : ", ") + szA + " does not go in that slot";
                tSlot.gbidItem = GBID_NONE;
            }
            for (const char * szGem : {szB, szC, szD})
            {
                GBID gbidGem = *szGem ? Item(szGem) : GBID_NONE;
                if (Valid(gbidGem))
                {
                    tSlot.gems.push_back(gbidGem);
                }
            }
        }
        else if (sscanf(szLine, "potion %127s", szA) == 1)
            gbidPotion = Item(szA);
        else if (sscanf(szLine, "skill %d %127s %d", &n, szA, &r) >= 2 && n >= 0 && n < 6)
        {
            arSkills[n].snoPower = Power(szA);
            arSkills[n].eRune = r >= 0 && r < 5 ? r : -1;
        }
        else if (sscanf(szLine, "passive %d %127s", &n, szA) == 2 && n >= 0 && n < 4)
            arPassives[n] = Power(szA);
        else if (sscanf(szLine, "cube %d %127s", &n, szA) == 2 && n >= 0 && n < 4)
            arCube[n] = Item(szA);
    }
    fclose(file);

    PlayerClass eClass = PlayerGetPlayerClass(&tACD);
    if (nClass >= 0 && nClass != eClass)
    {
        Say(std::string("armory: loadout ") + std::to_string(nSlot) + " is for a " + kClassNames[std::min(nClass, 6)] + ", this hero is a " +
            kClassNames[std::min((int)eClass, 6)]);
        return;
    }

    // Gear: the hero's own copies first, then new ones in the stash.
    LoadoutSavedData & tLoadout = tPlayer.tLoadouts[nSlot - 1];
    int nIconKept = tLoadout.nTabIcon;
    tLoadout.Initialize();
    tLoadout.nTabIcon = nIcon >= 0 ? nIcon : nIconKept;
    std::vector<ACDID> taken;
    int nMade = 0, nReused = 0, nLost = 0;
    std::vector<std::pair<GBID, int>> gemsWanted;
    std::vector<GBID> gemsSocketed;   // already in the chosen gear
    for (int i = 0; i < NUM_PLAYER_BODYSLOTS; i++)
    {
        ArmorySlot & tSlot = arSlots[i];
        if (!Valid(tSlot.gbidItem))
        {
            continue;
        }
        ACDID idItem = ArmoryFind(tACD, tSlot.gbidItem, eRank, &taken, true).idFound;
        if (idItem != ACDID_INVALID)
        {
            nReused++;
        }
        else
        {
            idItem = ArmoryCreate(tACD, tSlot.gbidItem, eRank, 1, true);
            nMade += idItem != ACDID_INVALID;
        }
        ActorCommonData * ptItem = ACDTryToGet(idItem);
        if (ptItem && !tSlot.gems.empty())
        {
            ptItem = ACDTryToGet(ArmorySockets(*ptItem, tPlayer, (int)tSlot.gems.size()));
        }
        if (!ptItem || !InStashOrBag(ptItem->id, tACD.id))
        {
            nLost++;
            continue;
        }
        taken.push_back(ptItem->id);
        PlayerLoadoutItemUpdate(tLoadout.tEquipment[i], *ptItem);
        for (int g = 0; g < tLoadout.tEquipment[i].nSocketsCount && g < 3; g++)
        {
            gemsSocketed.push_back(tLoadout.tEquipment[i].gbidSockets[g]);
        }
        int nSockets = std::min((int)tSlot.gems.size(), std::min(3, (int)ptItem->AttributesGetInt(ATTRIBUTE_SOCKETS)));
        tLoadout.tEquipment[i].nSocketsCount = nSockets;
        for (int g = 0; g < nSockets; g++)
        {
            tLoadout.tEquipment[i].gbidSockets[g] = tSlot.gems[g];
            auto it = std::find_if(gemsWanted.begin(), gemsWanted.end(), [&](const std::pair<GBID, int> & p) { return p.first == tSlot.gems[g]; });
            if (it == gemsWanted.end())
                gemsWanted.push_back(std::make_pair(tSlot.gems[g], 1));
            else
                it->second++;
        }
    }

    // Gems: as many as the loadout's sockets need, counting the loose ones the hero has and
    // the ones already in the chosen gear. Legendary gems are made one by one and ranked up.
    int nGemsMade = 0;
    for (const std::pair<GBID, int> & tWant : gemsWanted)
    {
        uint64 nHave = ArmoryFind(tACD, tWant.first, ANCIENT_RANK_NONE, NULL, false).nCount;
        for (GBID gbidIn : gemsSocketed)
        {
            nHave += gbidIn == tWant.first;
        }
        int nNeed = tWant.second - (int)std::min<uint64>(nHave, tWant.second);
        if (nNeed <= 0)
        {
            continue;
        }
        if (!ItemIsJewel(tWant.first))
        {
            nGemsMade += ArmoryCreate(tACD, tWant.first, ANCIENT_RANK_NONE, nNeed, true) != ACDID_INVALID ? nNeed : 0;
            continue;
        }
        for (int k = 0; k < nNeed; k++)
        {
            ActorCommonData * ptGem = ACDTryToGet(ArmoryCreate(tACD, tWant.first, ANCIENT_RANK_NONE, 1, true));
            if (!ptGem)
            {
                continue;
            }
            nGemsMade++;
            int nRanks = nGemRank - (int)ptGem->AttributesGetInt(ATTRIBUTE_JEWEL_RANK);
            if (nRanks > 0)
            {
                SItemUpgradeJewel(*ptGem, nRanks, tACD);
            }
        }
    }

    // The potion goes in the backpack, where the potion button takes it from.
    if (Valid(gbidPotion))
    {
        ACDID idPotion = ArmoryFind(tACD, gbidPotion, ANCIENT_RANK_NONE, NULL, false).idFound;
        if (idPotion == ACDID_INVALID)
        {
            idPotion = ArmoryCreate(tACD, gbidPotion, ANCIENT_RANK_NONE, 1, false);
            nMade += idPotion != ACDID_INVALID;
        }
        if (const ActorCommonData * ptPotion = ACDTryToGet(idPotion))
        {
            PlayerLoadoutPotionUpdate(tLoadout.tEquippedPotion, *ptPotion);
        }
    }

    SigmaMemoryCopy(tLoadout.tActiveSkills, arSkills, sizeof(arSkills));
    SigmaMemoryCopy(tLoadout.snoTraits, arPassives, sizeof(arPassives));
    SigmaMemoryCopy(tLoadout.gbidLegendaryPowers, arCube, sizeof(arCube));
    Blizzard::String::Copy(tLoadout.usName, name.c_str(), sizeof(tLoadout.usName));
    tLoadout.bEmpty = FALSE;
    PlayerSendHeroStateLoadoutToClient(tPlayer, nSlot - 1, TRUE);

    std::string summary = "armory " + std::to_string(nSlot) + (name.empty() ? "" : " (" + name + ")") + ": " + std::to_string(nReused) +
                          " owned, " + std::to_string(nMade) + " made, " + std::to_string(nGemsMade) + " gems made";
    if (nLost)
    {
        summary += ", " + std::to_string(nLost) + " did not fit in the stash";
    }
    if (!problems.empty())
    {
        summary += "; " + problems;
    }
    Say(summary);
    if (bEquip)
    {
        SPlayerLoadout_Equip(tPlayer, nSlot - 1);
        // What is on now, as the armory screen would show it.
        int nPieces = 0, nWorn = 0, nGems = 0;
        for (int i = 0; i < NUM_PLAYER_BODYSLOTS; i++)
        {
            ACDID idWant = ACDFromANN(tLoadout.tEquipment[i].annItem);
            if (idWant == ACDID_INVALID)
            {
                continue;
            }
            nPieces++;
            ActorCommonData * ptWorn = ACDTryToGet(ACDInventoryGetSquareItem(tACD, i + SLOT_PLAYER_BODYSLOT_START, cgptNull));
            if (ptWorn && ptWorn->id == idWant)
            {
                nWorn++;
            }
            if (ptWorn && ptWorn->id == idWant && ItemHasSockets(*ptWorn))
            {
                ACDInventoryIterateSlot(*ptWorn, SLOT_ITEM_SOCKETS, NULL, [](const InventoryLocation & tLoc, void * p) -> BOOL {
                    ActorCommonData * ptHost = ACDTryToGet(tLoc.idACDContainer);
                    *(int *)p += ptHost && ACDTryToGet(ACDInventoryGetSquareItem(*ptHost, tLoc.eSlot, tLoc.pt)) != NULL;
                    return TRUE;
                }, &nGems, FALSE, FALSE);
            }
        }
        Say("armory " + std::to_string(nSlot) + " equipped: " + std::to_string(nWorn) + " of " + std::to_string(nPieces) + " pieces worn, " +
            std::to_string(nGems) + " sockets filled");
    }
    WriteLoadouts(tPlayer, tACD);
}
