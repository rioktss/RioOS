// MIT License - Copyright (c) 2026 Rio okta kusuma (this wrapper only)
//
// The IWAD that is part of the kernel image: Freedoom Phase 1 (BSD 3-clause, see games/doom/wad/FREEDOOM-COPYING.txt and
// games/doom/NOTICE.md). Replace games/doom/wad/freedoom1.wad before building to build in another WAD, or put a WAD of your own in
// ~/games/doom of the running system: that one is used first.
    .section .rodata
    .balign 4096
    .global rio_doom_wad_start
rio_doom_wad_start:
    .incbin "games/doom/wad/freedoom1.wad"
    .global rio_doom_wad_end
rio_doom_wad_end:
    .balign 16
