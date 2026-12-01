# Diablo III 2.7.7 desktop v1: no-Switch worktree checkpoint

**Status: independent input generation and native component tests, not a playable
PS4-only build.** A clean configure with `-DD3_NO_SWITCH=ON -DD3_SIZE_HINTS=`
stopped at the desktop profile gate. The 2.7.7 PS4 update CoreTOC was not
available as readable metadata. The older base CoreTOC and archive directory
names were useful previews but are not replacements. No game session was
launched, so title, character creation, town, combat, and saving/reloading are
unverified.

Both `astra/no-switch-main` branches were based on their respective 2.7.7
`dev` branch (Decomp `4065cf1`, Recomp `515c2de`). The normal Switch profile
remains separate. See each worktree's Git log for the individual commits.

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

## Separate sources and protection boundary

The stager refuses a sector marked protected by the archive. Two exploratory
probes invoked the existing archive reader before filtering on that flag. The
protected-sector outputs and derived scan findings were discarded, and no
such output was used in the committed generators or validation results. No
PS4 executable or module file was opened. Preview assets and references stayed
in local scratch; no asset, extracted table or generated binding is tracked.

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
