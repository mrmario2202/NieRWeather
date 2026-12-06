# NieR:Automata data inventory (weather mod) - REPORT

Status: IN PROGRESS (resumed run, 2026-11-08). Sections are filled incrementally.
Scope: read-only inventory of `<game>\data` (Steam buildid 25901062).

## Tools (all self-written, read-only on the game folder; run with `python -I`)
| script | purpose |
|---|---|
| tools/cpk.py | pure-Python CRI CPK reader (@UTF incl. XOR-decrypt, TOC/ITOC, CRILAYLA). `list`/`extract`/`header` |
| tools/native/crilayla.c | optional C CRILAYLA decompressor (build the .dll yourself with zig cc), auto-used by cpk.py |
| tools/dat.py | PlatinumGames DAT/DTT lister/extractor |
| tools/deep_inventory.py | lists every sub-file of every DAT/DTT/EFF/EVN/PAK in every CPK + loose dirs |
| tools/extract_tree.py | extracts CPK entries, unpacks DATs recursively, converts BXM to XML |
| tools/bxm.py | BXM/binary-XML to XML |
| tools/lay.py | Layout.lay (world-grid placement) reader |
| tools/compare_loose.py | loose data/<dir> files vs CPK originals, per DAT sub-file SHA1 |
| tools/steam_manifest.py, tools/verify_depot.py | Steam depot manifest reader + game-folder verification |
| tools/strings_of.py | printable strings of a CPK entry / DAT sub-file |

## Inventories (inventory/)

The generated inventories (and the Steam manifest / depot verification output) are not part of the public
repository: they are listings derived from the game's own data files. Regenerate them locally from your own copy
of the game with the tools above. `tools/zone_map.py` also needs `approxMapOffsets` from NieR2Blender2NieR
(not included).

- cpk_files.tsv: every file in every data*.cpk (cpk, path, size, extract_size, offset) - 9,859 entries.
- dat_contents.tsv: every sub-file of every DAT/DTT/EFF/EVN/PAK (one nesting level expanded) incl. loose dirs - ~78.7k rows.
- loose_vs_cpk.tsv: loose ba/bg/wd1/wd3/wd5 files compared against their CPK originals.
- subphases.tsv: every sub-phase (story checkpoint) from ph*/p*_sub.bxm with room code, JP comment, player pos.

(Sections below pending.)
