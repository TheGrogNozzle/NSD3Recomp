# Diablo III 2.7.7 desktop v1: no-Switch worktree checkpoint

**Current status: strict no-Switch bootstrap passes.** The worktrees built
against its validated outputs, and a strict-profile test run reached New
Tristram from the title screen with the PS4-only pack. The current SNO list
has 1,780 fixed registrations, 234 platform/profile exclusions, 20 documented
optional omissions, and no unresolved required slots. The earlier hero creation,
combat, and save/reload playtests used an explicitly marked scratch preview.

Both `astra/no-switch-main` branches were based on their respective 2.7.7
`dev` branch (Decomp `4065cf1`, Recomp `515c2de`). The normal Switch profile
remains separate. See each worktree's Git log for the individual commits.

## Official PS4-only pack

- Recomp merged `8de2de7` as `77c177d`. Commit `e60b24b` allows a prebuilt
  pack under `D3_NO_SWITCH` only when its `ps4pack.txt` contains the exact
  full-pack marker. Both configure and startup reject an unmarked pack,
  including per-part-only markers; the runtime rechecks environment
  overrides. The legacy in-build packer and its removal rule do not run
  in this profile. Eight Recomp Python tests and the native PCM probe passed.
- The official command uses descriptors dumped by the compiled desktop
  preview, not a Switch donor. The game root contains only 135 links into
  the local PS4 base/update archives. The private preview was built with
  `D3_NO_SWITCH=ON`, `D3_MOD_LOOSE_FILES=1` and an empty `D3_SIZE_HINTS`.
  Neither the Switch-data extraction target nor the Vorbis extraction
  rule appears in its Ninja graph. The strict configure still refuses a
  checkout without the completed desktop manifest.
- The official pack produced 137,771 files (29 GiB) outside both worktrees
  without `--data`. Its manifest carries the full pack marker and all eight
  part markers. The shader tool translated 1,373 of 1,378 programs; all five
  failures were constant-buffer planning errors. Both authored Metal files
  were copied beside the translations. No changes were made to the protected
  converter or renderer sources.
- Decomp `99c645c` and `5a81f28` resolve 18 more roles than the prior 1,587.
  The actual desktop bootstrap resolves 1,605 of 2,034 fixed roles, with 12
  explicit exclusions, 116 extras, and 417 unresolved. Strict bootstrap
  exits without installing any outputs; no incomplete manifest is accepted.
  Fourteen focused SNO tests passed. The scratch Switch oracle matched 1,447
  typed names at `99c645c` and all three additions at `5a81f28`. At that
  checkpoint the menu filigree actor was still unresolved.
- The first official-pack launch rendered the autosave and title art,
  including the first-run license dialog. A timed press inadvertently
  advanced that dialog before it was identified. The preview was stopped
  and that disposable save folder was set aside permanently. Do not script
  the first-run license confirmation without explicit approval. No hero data
  was written in this run. The autosave notice still requests the missing
  Switch-specific text key. A part-only test pack was rejected by both the
  actual preview build's CMake gate and the linked executable; startup
  refused it before initializing a save.
- A second single-instance launch with no scripted input, using a different
  fresh save directory, rendered “Press Any Button,” version C2.7.7.92380.
  That run ended at the title after 28 seconds, before the later authorized
  playtest. The scratch save inspector also tested all six requested field
  categories on synthetic input.

### Authorized fresh-profile playtest

On December 1, 2026, the owner explicitly approved accepting Blizzard's
in-game license on a new disposable desktop v1 test profile. I opened and
read the displayed End User License Agreement screen, then selected
**Continue** and verified the game advanced to display calibration. The
previous test preferences were not reused. The dialog refers to Blizzard's
full terms online; the direct website returned HTTP 403. No EULA flag or
save file was edited to bypass the flow.

The fresh run created a level-one female Barbarian, selected the Normal
Act I campaign, and loaded New Tristram (client world 71150, local player
present, loading flag clear). Hero Creation and the main menu rendered;
their missing optional focus decoration displayed the purple Bad Data
actor. The first town presentation was entirely black, and a later
diagnostic displayed the old loading artwork after the client had entered
the live world.

The game wrote hero and account files on exit. After starting a new
process on the same profile, the starter axe and shield reappeared and the
observed hero/account protobuf bytes matched their pre-wrap bytes exactly.
The decoded starter inventory, Bash assignment, and active Fallen Star
quest matched too. This was real save/load of the starter state, not yet
proof of combat loot, a deliberately changed skill, a completed quest
step, or earned gold. The observer logged before the game's existing
save wrapper and after a successful load; it did not change the format.

The Metal draw log showed the rejected world pipelines were all using the
error shader, not unconverted programs. For example, the source copy
shader's valid SNO was opened from the pack and registered in the cache
during startup, then its map entry became invalid at the world transition.
Reopening shaders synchronously from the fast render lookup proved the
files were readable, but raced the normal loader in the scratch experiment
and was abandoned. The exact lifetime fix needs a successful in-world test.

The scratch experiment that prevented a shader purge rendered New Tristram
and the Slaughtered Calf Inn. A narrower desktop-only fix in Decomp
`573f75b` leaves the shader bank alone in the non-required definition
sweep at world teardown, without changing the fast lookup, graphics reset
or the ordinary Switch path. The narrow fix rendered the town after
relaunch with no other game active; the recorded frame trace had no shader
fallbacks. None of the protected Recomp files was edited.

I fought the Risen at the gate and in the inn, crossed the town checkpoint,
reached level 2, unlocked Hammer of the Ancients, gathered 23 gold, and
advanced The Fallen Star to step 50 (talk to Captain Rumford). Those
changes survived a quit and relaunch. I then used the character menus
to move the equipped Weathered Hand Axe into the backpack and clear
Bash. I used the in-game Quit and Exit Game confirmations. The next
process loaded the prior hero and account bytes exactly. In the resumed
town, the axe was still in the backpack and the gold and quest step
matched. Bash was re-added after joining the world even though its
saved slot was correctly empty, so this is not proof an explicitly
cleared starter slot remains empty in play.

A separate positive change test re-equipped the axe, moved the Buckler
into the backpack, and explicitly assigned Hammer of the Ancients in
the secondary skill menu. Before the fix, the post-parse protobufs
matched byte-for-byte, but entering town silently unassigned Hammer.
The loaded hero already had its saved skills and ownership attributes.
Installing the class skill kit on the fresh actor was being treated
as a kit change and reset those slots. Decomp `77e6141` installs the
initial kit without resetting a loaded desktop hero. New heroes, actual
kit changes, and mastery/rune validation retain their existing behavior.
The wire format was not changed.

I then relaunched once more with the narrow patch and an unchanged copy
of the just-saved test profile. The decoded comparison and raw hero and
account bytes matched, including 10 saved achievement records. The actual
town UI also showed the Buckler in the backpack, Hammer assigned in the
secondary slot, 23 gold, and the objective to talk to Captain Rumford
(The Fallen Star step 50). Paragon was not earned or allocated. All live
observations used scratch-only instrumentation and a disposable save.
The two changed Decomp translation units passed syntax checks with and
without the desktop macro. Sixteen SNO and eight Recomp tests passed.

The purple Bad Data highlight, some black silhouettes, and five shader
translation errors were visible in this preview. None prevented these tests.

Decomp `e27fe09` added 13 verified registrations, and `a6653fd` added three
more. At that checkpoint strict bootstrap reported 1,621 fixed roles, 401
unresolved, 12 exclusions, and 116 typed extras. Sixteen SNO tests pass.
The scratch Switch oracle matched 1,475 typed names after the first of
those commits; the three additions in the second commit also matched.

## Desktop runtime patches

Recomp `c19acd1` patches build-directory copies under `D3_NO_SWITCH`;
Decomp `00404d6` restores the original source. The desktop overlay handles
offline Switch authentication and removes the issuer include, bounds
achievement lookup, reports asset-version mismatches, handles uninitialized
NVN textures at early exit, and rejects retired Lua crafter IDs. The
shader-purge workaround in `573f75b` was later reverted; see the reload
regression test below. No protected Recomp source file was edited directly.

The original hero save restores `ATTRIBUTE_SKILLKIT`; desktop v1 intentionally
does not persist it. The normal setter interpreted an unset kit on a fresh
actor as a change and cleared the skills already loaded from disk. The
desktop overlay seeds the loaded hero's default kit just before the
existing setter, so the latter skips the unnecessary reset but still
handles new heroes and real kit changes. This preserves the v1 save format
and avoids moving the surrounding restore steps.

The desktop preview linked, and all seven affected translation units
compiled with desktop mode off and no desktop patches. A desktop-window
reload of a disposable copy reached New Tristram and showed Hammer of the
Ancients assigned in the secondary slot. The equipped axe, 23 gold and
the Captain Rumford objective were present. The test copy exited normally.
The scratch window harness supplied input after observed frames; it was not
committed. No new strict-profile or stock retail link is claimed.

### Same-process shader reload regression

Recomp merge `44aec11` brought in `331a09f`: Loose Files now lets the
prefetcher reload assets that loaded successfully and were later dropped.
Decomp `391e6c5` reverts the shader-purge skip without changing the purge
itself. Decomp's tracked C++ source contains no remaining `D3_NO_SWITCH`
code.

The PS4-only preview linked. Using the approved test save in a private
copy, I entered New Tristram from the title screen, used the in-game Quit
confirmation to end the game, and then selected Continue from the menu in
the same process. The trace verified that the normal purge ran between
visits and the same loose shader files were requested again. New Tristram
rendered on the second visit, player movement worked, and the
fast shader lookup logged zero fallbacks throughout the run. No
`D3_LOAD_WORLD` shortcut was used; the test process exited normally.
At that checkpoint all 48 Decomp desktop tests and eight Recomp tests passed;
the strict-bootstrap SNO blocker was still open.

## Offline SNO registration audit

The existing static ELF decoder traced the original registration routine
in scratch, without starting the game. Of the 401 earlier gaps, 157 had an
original PS4-enabled typed name present in the PS4 CoreTOC. Another 24 had
a match only under a different platform mask and were not treated as PS4
bindings. The TOC gives type and name, but cannot recover the original
slot assignments by itself.

Decomp `3c0b385` adds 50 typed registrations via desktop rules and families,
including menu filigree, lighting, interaction effects, and the paired
Adventure Mode narration/subtitle slots. All 50 matched the original PS4
enabled slot's type and name. The tracked generator reads only the PS4
CoreTOC and tracked source; the original executable is a scratch test
oracle, not a generator input. A preview run that forbade subprocesses
and opens of console executables or RomFS produced the same output
byte-for-byte. All 18 focused SNO tests passed. Strict bootstrap still
rejects 351 unresolved slots and certifies no output: 1,671 fixed slots,
12 explicit exclusions, 116 typed extras. No game launch or new runtime
check was performed for this change.

Parallel follow-up: Decomp `7b61dd2`, `dbefe0f`, `cdd6bce` and
`25e0881` added 108 fixed registrations. Of these, 107 matched the original
PS4-enabled type and name, and one uses the PS4 blank banner pattern for
nameplates rather than the absent exact variant. None of the previous
fixed bindings changed. The source-scoped profile decisions in `3628482`,
`81e62c8`, `f3228f7`, and `3e6b80a` left 205 additional PC-only,
reserved, editor, or unavailable-mode roles unregistered. They are
reported as exclusions rather than as assets found. Console tutorial
metadata, the supported console HUD, and Brawling registrations are
preserved. That pass ended with 1,779 fixed, 217 explicit exclusions, 38 unresolved,
and 116 typed extras. The strict gate still rejected that profile;
remaining gaps include active interaction effects, the Siegebreaker
grab's intermediate actor, and two seasonal powers. Do not fill these with
unrelated same-group assets.
 The preview compiled and linked with the final
generated include, without a second playtest. All 48 Decomp desktop tests
(including the native overlay and protoc round-trip checks) and eight
Recomp tests passed. Strict bootstrap exited 1 without writing a stamp.

### Strict bootstrap and the last 38 roles

Decomp `d86cd36` and Recomp `36e30b2` finish the required SNO subset.
One registration differs from the Switch oracle: the original neutral
Mirror Image actor is absent, so the desktop uses the PS4 male Mirror
Image actor as a temporary clone. The original code immediately swaps to
the victim's appearance. A desktop-only patch rejects a missing actor,
stale target, or failed summon before attaching a pet or immobilizing the
victim. A native fixture executed the actual patched function's success
and failure branches. This was not tested in a live Siegebreaker encounter.

Seventeen more slots were excluded as hitherto unsupported PC arena,
editor/test, or Switch prompt roles. The PS4 Cross prompt is selected only
for the PlayStation controller scheme, avoiding the wrong physical glyph
on other schemes. Twenty remaining slots are explicit optional omissions
when the typed asset is genuinely missing, not when lookup is ambiguous.
This covers, for example, co-op sounds, vacuum pickup visuals, and two
missing dedicated Kanai powers. The physical pickup is not disabled.
A read-only audit checked 3,236 PS4 Power definitions and 19,377 Actor tag
maps when assessing the unused old zombie summon and Holy death proxy;
ordinary Triune monsters point to their own matched summon actors.

The real `--no-switch` bootstrap wrote and certified 57 private outputs
using the local PS4 metadata and protoc 2.6.0. A clean build with
`D3_NO_SWITCH=ON` and empty `D3_SIZE_HINTS` linked with the production
manifest gate; the Ninja graph contained no Switch extraction or Vorbis
setup extraction. Fifty Decomp desktop tests and nine Recomp tests passed.

A separate strict-profile run used the same manifest and a private copy
of the approved hero save, with scratch-only input and telemetry. New
Tristram rendered from the title with zero shader fast-path fallbacks.
Switching live from theme off to Season 20 enabled the unrestricted Kanai
attribute; Season 22 instead enabled the fourth-slot attribute; switching
off cleared both. The test did not equip or persist a fourth-slot power.
The process exited normally.

This is separate from generating the full runtime pack on a fresh machine.
The existing PS4 packer still takes a type-layout JSON supplied through
`--types`; our earlier pack obtained it from the desktop executable's
`D3_DUMP_TYPES` startup hook. A completely offline pack setup still needs
a source-based or build-only descriptor generator. No changes were made
to the packer or the Loose Files hook.

## Loose Files merge and title-screen follow-up

Recomp merged `dev` at `6471e35` as `a2c3447`. The test used
`D3_NO_SWITCH=ON`, an empty `D3_SIZE_HINTS`, `D3_MOD_LOOSE_FILES=1` and
1920x1080 rendering. Recomp `26ec539` makes that render size the default
for this standalone PS4-font configuration. A scratch diagnostic CMake
copy identified the inputs as a preview; the production strict bootstrap
and its CMake gate were not relaxed.

Observed startup sequence:

| Launch | Blocker and outcome |
|---|---|
| Raw PS4 CPKs, with the merged hook | The hook accepted Anim 130 as 129; the previous `HealthGlyph_heart_idle_0` error did not recur. Unconverted appearance assets `Water_surface` (17479) and `Default_Character_Looks` (14257) were version 305 vs expected 306. Fallback dereferenced a null archive handle. |
| Partial converted pack | Another unconverted appearance, `x1_monk_dashingStrike_barrage_fxModel` (365111), had the same mismatch. The first categorized trap was the `Global` sound bank (36843), PS4 50 vs expected 46. |
| Prioritized conversions | Preload advanced through the converted files and uncovered further banks in order: `Combat` (36828), `UI_Console` (269774), and `Character_Global` (59443). |
| Complete PS4-only scratch conversion | No asset-version failure or crash logged. Captured the autosave notice, then the rendered Diablo III Eternal Collection title with `PRESS ANY BUTTON` and version `C2.7.7.92380` at frame 600. Stopped the diagnostic at 35 seconds. The preceding autosave notice still showed a missing Switch-specific string key; it did not block progression. No button was pressed and gameplay/save reload was not verified. |

The scratch build was generated and linked from the two isolated branches.
`ps4game.py` created 50 base/update CPK links and 85 patch links. The merged
`D3_DUMP_TYPES` mode exported descriptors from this compiled host preview.
A scratch-only adapter invoked the checked-in PS4 converters with explicit
host group versions from tracked Decomp source, not from a Switch donor.
It supplied a PS4-only texture set for materials and an empty font seed
to convert the PS4 glyph atlases without merging Switch fonts. It staged
33,710 textures, 424 UI layouts, 3,823 materials, 22,117 particles,
11,494 models, five enUS fonts, 1,566 shader files, 4,542 sound-bank
definitions and 60,080 sample files. There were 1,373 successful PS4 shader
translations and five failures; the authored FXAA/gamma sources were also
staged. This verifies title, not complete shader or audio coverage.
Screenshots, the type export, extracted/converted files, and the temporary
adapter and startup runner stayed in scratch.

Decomp commits `d3bb089`, `2e258db`, and `8f93044` resolve 362 more fixed
roles. The real 2.7.7 PS4 TOC now yields **1,417 / 2,034 fixed**, 12
explicitly excluded, 605 unresolved (568 no match under known spellings,
36 untyped, one ambiguous), and 116 extras. No audited startup role is
missing. The scratch NX oracle shows 1,287 same typed names, 36 authored
same-group alternates, 94 desktop-only and 431 reference-only, with no
group mismatches. The actual strict invocation still exits before writing
a manifest. Nine focused SNO tests and the generated C++ registration probe
passed.

**Historical handoff:** This run demonstrated title using the existing
converters, but did not demonstrate the official pack CLI. The temporary
adapter was discarded. No changes to the merged header hook, FS or Metal
were needed to reach title. The untranslated shaders and the autosave
string remain separate issues.

## Updated PS4 archive and link follow-up

- Recomp `eb17621` reads flagged PS4 CPK zlib packets with the XOR64 step in
  the tracked game reader. It stages only named metadata, privately. The
  existing CPK reader reproduced the selected `CoreCommon.cpk` TOC byte for
  byte; structural checks found 215,319 entries across 64 groups. Staging
  from the PS4 base and 2.7.7 update yielded 56 metadata files plus the
  names-only catalog. Probes did not read any PS4 executable or modules.
- Decomp `ac50569` expanded the typed roles to 1,055 of 2,034 fixed slots,
  plus 117 extra slots. The desktop profile explicitly excludes 12 slots.
  Of the 967 unresolved, 929 lack a match under the known spellings, 37
  lack a typed mapping, and one is ambiguous. All individually audited
  smoke-floor roles resolve. The expanded include passed a native slot
  registration probe. Against the NX scratch oracle: 971 exact typed
  names, 14 alternate names in the same group, 769 oracle-only and 70
  desktop-only. No unresolved slots were silently turned into successful
  registrations.
- Decomp `9237948` completes strict Lua generation: 1,123 commands and
  3,371 constant names. The scratch comparison found 3,356 exact constant
  values and 15 deliberate desktop differences: seven retired crafter
  aliases, seven legacy quest constants (including an inert flag), and the
  signed 32-bit StringList sentinel. The native Lua tests also checked that
  the retired crafter IDs cannot index the native crafter array.
- Actual strict bootstrap with stock protoc 2.6.0 stops at the 967
  unresolved SNO roles; it writes no marker. CMake in the real worktree
  correctly stops at the bootstrap gate with `-DD3_NO_SWITCH=ON
  -DD3_SIZE_HINTS=`. A private scratch CMake copy identified its input
  manifest as a diagnostic preview, not as desktop v1. In that copy, all
  57 generated inputs configured and linked an arm64 macOS `d3` binary.
  The Ninja graph had neither Switch extractor. No Switch ELF, NSO,
  RomFS or extracted data definitions were used for the link.
- A single-instance launch in a fresh save directory used 135 CPK paths
  whose targets all resolved to the user-supplied PS4 base or update.
  Metal initialized and CPKs opened through the 2.7.7 patch. The first
  identified blocker was `Anim/HealthGlyph_heart_idle_0` (SNO 8859,
  group 6): PS4 animation version 130 vs the loader's expected NX version
  129. The loader trapped before title (exit 133); no title frame was
  captured. Decomp `75f9464` logs mismatched versions and `0f48680`
  makes missing-asset preflight exit 1 instead of calling the uninitialized
  NVN texture finalizer. The diagnostic does not change acceptance rules.
- Verification with updated local fixtures: 31 desktop Decomp tests, two
  achievement schema tests, six Recomp Python tests, and the native PCM
  probe passed. No gameplay or live save round-trip was reached.

**Next runtime work:** validate PS4 animation v130's serialized layout
before accepting or converting it. Keep the asset-version choice separate
from Switch runtime emulation; changing the global platform would also
change unrelated input/UI and graphics behavior. Do not relabel version
headers without verifying the payload schema. Once the first mismatch is
resolved, continue tracing the PS4-only startup, especially UI, fonts and
translated Metal shaders. Claude-owned files were not changed.

## Input and oracle summary

The desktop generators consume only tracked source, authored rules and accessible
PS4 metadata. The Switch-derived files were separate scratch test oracles.

| Input | Difference and outcome |
|---|---|
| Hotbar anchors | All four PS4 HUD anchor records match byte-for-byte. |
| NVN entry points | Same 516 names, different order. Runtime lookup is by name. Both bootstrap and device passes resolved all 516 procedures in the native test with the null backend. Metal game startup was not exercised. |
| Issuer mapping | Removed from the offline profile; Switch token authentication is skipped. The normal profile still uses its own issuer data. |
| Mirror Image attacks | Two of three entries match. The PS4 `Wizard_ShockPulse` substitutes for absent `Wizard_ChargedBolt`. Not play-tested. |
| Font colors | Authored 40 opaque colors; 1/40 equal the Switch colors. Visual parity is not intended. |
| Error voices | 132/196 equal the Switch slots; 28 slots have authored sound tags. Other slots remain silent. |
| Vorbis setup packets | Intentionally zero in PCM mode. The native mixer produced all four expected samples from a synthetic bank, and a bank requiring an unavailable Vorbis setup stayed silent. A CMake PCM target was built with no game files, and Ninja had no Vorbis extraction rule for it. |
| Save attribute includes | All four differ: new desktop keys and selected fields, not a console import format. Account union 23 rows (19 source attribute IDs shared with Switch), account-wide 10 (8 shared), partition 13 (10 shared), hero 27 (17 shared). The retained exact key/attribute pair is hero level for the tracked demo seed. No live persistence validation. |
| Actor particles | 51 source-backed bindings, 43 exact tuples. Seven changed status selectors and one alternate effect are authored visual choices, not proven gameplay parity. |
| GBID rows | 123 typed PS4 rows validated; 120/123 key/name/type tuples match. Three desktop choices: use Barbarian as the default hero, reuse parts for the Common Scrap alias, and select the Imperius preorder-wing consumable. Source/catalog rules resolved 57 direct names, 45 family names and 21 explicit aliases. Prior already-accessible PS4 balance originals were used to test these rules; preparation of the full input set from an untouched PS4 asset tree is not demonstrated. |
| Achievement events | Same 135 IDs: 101 observed in the PS4 criteria, the rest from the tracked enum. Desktop labels/categories differ. Known and unknown ID lookup tested through native C++. |
| Controller maps | Full-pad gameplay and UI bit mappings match for all 16 actions in each mode, with different icon strings and no single Joy-Con table. The native test exercised all 65,536 masks per mode; in-game input was not tested. |
| Achievement asset protobuf | Independently authored protobuf, both available PS4 `.achu` payloads decode and re-encode byte-for-byte using protoc 2.6.0. Both native consumers compiled in the header probe. The sharing field's tag remains provisional because it was absent from both PS4 fixtures. |
| Lua registration | All 1,123 commands, four getters, three classes and 12 ordered type slots match the scratch oracle. Eight diagnostic type aliases are simpler. 3,327/3,371 constants are present; 3,326 retain the oracle type and value, while one signed sentinel keeps the same low 32 bits. The 44 missing constants keep this preview out of strict mode. Native registration passed with a real Lua runtime and fail-if-called gameplay stand-ins. |
| Desktop save protobuf | Stock protoc 2.6.0 generated 42 private bindings from 21 authored families. Guild, PartyMessage and Settings have no tracked callers and are retired in this profile. The authored hero/account wire fixtures round-tripped across processes including inventory, skills/runes, quest state, achievements, gold and paragon. Three native message-size envelopes satisfy observed caller layouts without adding wire fields. All generated C++ files differ from the scratch Switch bindings as expected for the new wire format. All 21 generated C++ translation units and all 90 selected game translation units passed Clang syntax checks with the original layout assertions enabled. Full link and gameplay persistence were not exercised. The frozen key and wire rules are documented in Decomp's `docs/desktop-save-v1.md`. |
| Global SNO registrations | Update archive-name preview: 918 of 2,034 fixed slots, 11 explicit exclusions, 1,105 unresolved, 117 dense extras. Against 1,754 effective Switch fixed slots: 846 same typed name, 11 different names in the same group, 897 absent; 61 preview names have no active Switch entry. The older plain PS4 CoreTOC yields 703 fixed, 11 excluded, 1,320 unresolved and 108 extras. The native harness registered all preview entries once on each console mask and none on PC. Neither source constitutes a strict profile. |
| Middleware link globals | 275 of 286 extractor-list symbols were already defined in existing host objects. Authored definitions cover the other 11: four zero-initialized tables/globals, 256 primes, radix alphabet, one needed P-224 curve and four tuning thresholds. The zero-initialization, primes, alphabet and five curve parameters matched the scratch oracle. Other curves are omitted and four tuning thresholds intentionally differ. Native registry, number and curve tests passed. The full desktop game has not linked. |

## Integration and tests

- The complete component preview produced 57 private files: 15 includes
  and 42 authored binding files. This was preview mode, not a profile stamp.
  Strict bootstrap gave `missing accessible PS4 metadata: CoreTOC.dat` and
  wrote no strict marker. The clean Recomp configure refused to substitute
  other generated files. No successful clean link is claimed.
- 31 Decomp tests passed (including the two real-asset/synthetic achievement
  schema tests), five Recomp Python tests passed, and the native PCM mixer probe
  passed. The manifest and host tests checked incomplete/mutated profiles and
  refusal to use an existing unmarked save directory.
- Relevant implementation commits: Decomp `fb0b761` (auth), `28ccef7`
  (small tables and NVN), `db9f73f` (bootstrap), `3a678eb` (profile docs),
  `d306b53` (medium tables), `b8bd3ce` (achievement schema), `72adda8`
  (SNO), `21f46d3` (Lua), and `52b5c5b` (save contract). Recomp `91c3ad0`,
  `178c1c0` and `291e1a3` implement metadata staging; `3ff38bf` authors native
  link data; `b189e4b`, `12932cc` and `ff96153` cover the build profile,
  save isolation and PCM probe; `643189b` and `fde4ea2` validate the manifest.

## Private inputs

The initial checkpoint withheld the flagged archive packets while their
format and scope were being checked. The follow-up uses the game's XOR64
CPK packet decoder on the user's local PS4 assets. Scratch outputs remain
outside version control. No executable/module, key material from a dump,
asset, extracted table or generated binding is tracked.

## Runtime handoff

- `tools/ps4/**`: expose an import/staging route that consumes already accessible
  PS4 data only and does not compare to or template from Switch CPKs. The current
  pack remains an override and requires Switch RomFS. Prove UI, fonts, localized
  stringlists, and runtime texture/material formats. Audit non-PCM FSBs before
  enabling the zero-setup profile for a full game.
- `src/mods/loose_files.cpp` and `src/nn/fs/**`: agree on a PS4-only mount contract,
  validate archive/header/version handling, and fail closed for protected/unavailable
  assets. A metadata preview is not a runtime pack. The existing external staging
  tree has PS4 archive symlinks and converted groups; it did not establish game
  startup and was not used for it. The archive header hook needed to test that tree
  was in concurrent work, not in the baseline used here.
- `tools/ps4shader/**` and `src/gfx/metal/nvn_metal.mm`: verify translated vertex and
  fragment coverage for the title, menus, town and actors. The baseline translator
  excludes FXAA/gamma cases; demonstrate valid authored fallbacks or intentionally
  disable those passes. None of these files was edited in this run.

Once the static gates pass, link from a fresh build with no Switch input paths.
Use a fresh desktop save directory and run one game instance at a time. Verify
title, hero creation, town and combat. Make meaningful changes to inventory and
skills, quest state, an achievement, gold and paragon; quit and relaunch before
comparing. Leave `build/macos-277`, the main worktrees, and the Mods page's Build
button alone.
