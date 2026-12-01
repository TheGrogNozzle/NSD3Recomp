# NSD3Recomp agent notes

This branch's desktop v1 work is experimental. Do not use it with real saves.

- Use separate Git worktrees, build folders and save directories. Preserve the main
  checkouts and their existing builds. See NSDiablo3Decomp's **Experimental desktop
  v1 bootstrap** section for compiling source-derived inputs. Do not replace missing
  inputs with Switch-generated ones.
- `tools/stage_desktop_metadata.py --ps4 /path/to/base --ps4 /path/to/update --out /path/to/empty-scratch`
  reads selected metadata from local PS4 CPKs, using the game's XOR64 packet
  decoding for flagged zlib packets. It does not open PS4 executables or modules.
  `--allow-missing-coretoc` creates a names-only catalog for SNO previews. It is
  not a standalone runtime asset pack or a complete CoreTOC.
- Use `tools/ps4/ps4game.py --ps4 /path/to/PS4 --out /path/to/runtime-assets`
  to link the local PS4 archives into an isolated game root. Use
  `-DD3_MOD_LOOSE_FILES=1` for PS4 data and a private `D3_SNO_DIR` for the
  converted runtime pack. The archive hook covers unchanged group layouts
  only; the other groups still need real asset conversion.
- Test in a private build, for example:
  `cmake -S . -B build/desktop-v1 -G Ninja -DD3_NO_SWITCH=ON -DD3_MOD_LOOSE_FILES=1 -DD3_SIZE_HINTS= -DD3_DECOMP_DIR=/path/to/decomp-worktree -DD3_GAME_DIR=/path/to/runtime-assets -DD3_SAVE_DIR=/path/to/new-save`.
  Require a validated PS4-derived runtime asset tree before launching. Its
  `romfs/` directory name is a host layout convention, not permission to use Switch
  RomFS. This branch does not supply a complete PS4-only runtime asset preparation
  command. Do not use the ordinary CMake `D3_PS4_PACK` integration in this
  profile; it still expects a Switch comparison tree. The no-Switch profile
  with Loose Files defaults to 1920x1080 so it selects the PS4 font atlases.
  In an existing CMake cache, pass `-DD3_MOD_RENDER_SIZE=1920x1080` explicitly.
- The no-Switch build selects the zero-setup PCM audio profile. PCM banks and
  self-contained Ogg files do not need an executable-derived Vorbis setup;
  FSB Vorbis banks with those setups unavailable stay silent. On Mac,
  `cmake --build build/desktop-v1 --target d3_pcm_probe` builds a synthetic
  audio test once configuration succeeds. This probe can also be built using
  `-DD3_PCM_BANKS=ON` in an ordinary test configuration without game files.
- Do not import console or legacy Recomp saves. Desktop v1 initializes a fresh
  save directory and refuses an existing unmarked one. Never use `build/macos-277`
  or the Mods page's Build button for worktree probes; never run two game instances
  during a test.
- Never track game files or generated inputs and do not open PS4 executable or
  module files, decrypt protected content, or copy SDK headers. Do not put absolute
  personal paths in tracked files. GPL code stays in NSD3Recomp. Follow the current
  file-ownership boundaries for concurrent work.
