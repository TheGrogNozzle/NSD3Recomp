# NSD3Recomp agent notes

This branch's desktop v1 work is experimental. Do not use it with real saves.

- Use separate Git worktrees, build folders and save directories. Preserve the main
  checkouts and their existing builds. See NSDiablo3Decomp's **Experimental desktop
  v1 bootstrap** section for compiling source-derived inputs. Do not replace missing
  inputs with Switch-generated ones.
- `tools/stage_desktop_metadata.py --ps4 /path/to/base --ps4 /path/to/update --out /path/to/empty-scratch`
  reads selected metadata from local PS4 CPKs, using the game's XOR64 packet
  decoding for flagged zlib packets. The one exception to not reading PS4 executables:
  it looks for the game's text colour and error sound tables in the copy's own `eboot.bin`
  (as stored, no decryption) by SHA-256 and stages them as `font-colors.bin` and
  `error-sounds.bin`, the actor particle table as `actor-particles.bin` (issues 245, 252), and the
  game's 24 protobuf descriptors and four saved-attribute tables as `console-formats/` (the
  console's save and message formats; NSDiablo3Decomp `tools/desktop_console_formats.py`). Nothing else.
  `--allow-missing-coretoc` creates a names-only catalog for SNO previews. It is
  not a standalone runtime asset pack or a complete CoreTOC.
- Use `tools/ps4/ps4game.py --ps4 /path/to/PS4 --out /path/to/runtime-assets`
  to link the local PS4 archives into an isolated game root. Use
  `-DD3_MOD_LOOSE_FILES=1` for PS4 data and a private `D3_SNO_DIR` for the
  converted runtime pack. The archive hook covers unchanged group layouts
  only. Build the pack in a new private folder with
  `python3 tools/ps4/ps4pack.py --no-switch --ps4 /path/to/PS4 --out /path/to/pack --all-textures --fonts --strings --ui --materials --particles --models --soundbanks --shaders /path/to/programs --types /path/to/types277.json`.
  `--strings` is needed for the autosave and other UI text. The step-by-step guide for
  people is [docs/PS4-ONLY.md](docs/PS4-ONLY.md). Supply the 2.7.7 descriptors from a desktop preview build with Loose Files
  enabled and `D3_DUMP_TYPES` set (the process dumps and quits). Do not use
  `--data`. Translate the resulting GNM programs with `tools/ps4shader`'s
  `ps4shader` executable, copy the authored `.metal` files beside the translated
  shaders, and set `D3_PS4_SHADERS` to that directory.
  The translator also writes `<hash>.spv` and `<hash>.vk` for the Vulkan renderer
  (Windows, Linux); test that path on a Mac with `-DD3_MAC_VULKAN=ON` (MoltenVK) in a
  build folder of its own.
- Test in a private build, for example:
  `cmake -S . -B build/desktop-v1 -G Ninja -DD3_NO_SWITCH=ON -DD3_MOD_LOOSE_FILES=1 -DD3_SIZE_HINTS= -DD3_DECOMP_DIR=/path/to/decomp-worktree -DD3_GAME_DIR=/path/to/runtime-assets -DD3_SAVE_DIR=/path/to/new-save`.
  Require a validated PS4-derived runtime asset tree before launching. Its
  `romfs/` directory name is a host layout convention, not permission to use Switch
  RomFS. Set `D3_SNO_DIR` in the launch environment or use `-DD3_SNO_DIR=/path/to/pack`
  at configure time. The pack must have the exact `#pack<TAB>no-switch` line in
  `ps4pack.txt`, using a literal tab. A per-part marker alone isn't sufficient.
  Under `D3_NO_SWITCH`, passing `D3_PS4_PACK` requires a prebuilt marked pack
  (from `D3_SNO_DIR` or the configured save folder's `loose/` subfolder); it does
  not invoke the legacy packer or remove existing files. The no-Switch profile
  with Loose Files defaults to 1920x1080 so it selects the PS4 font atlases.
  In an existing CMake cache, pass `-DD3_MOD_RENDER_SIZE=1920x1080` explicitly.
- The no-Switch build selects the zero-setup PCM audio profile. PCM banks and
  self-contained Ogg files do not need an executable-derived Vorbis setup;
  FSB Vorbis banks with those setups unavailable stay silent. On Mac,
  `cmake --build build/desktop-v1 --target d3_pcm_probe` builds a synthetic
  audio test once configuration succeeds. This probe can also be built using
  `-DD3_PCM_BANKS=ON` in an ordinary test configuration without game files.
- Do not import console or legacy Recomp saves. Desktop v1 initializes a fresh
  save directory and refuses an existing unmarked one. A build with the console formats
  (`D3_CONSOLE_FORMATS`, from the bootstrap marker's `"formats": "console"`) marks its folder
  "Desktop Save v2" and upgrades a v1 folder once (`src/desktop/save_upgrade.cpp`, tables in the
  decomp's private `save_upgrade.inc`), copying the old files to `desktop-v1-backup/` first. Never use `build/macos-277`
  or the Mods page's Build button for worktree probes; never run two game instances
  during a test.
- Never track game files or generated inputs and do not open PS4 executable or
  module files (beyond the table lookups above), decrypt protected content, or copy SDK headers. Do not put absolute
  personal paths in tracked files. GPL code stays in NSD3Recomp. Follow the current
  file-ownership boundaries for concurrent work.
