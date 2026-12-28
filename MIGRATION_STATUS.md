# ADFS Common V2 migration

Version 0.2 adds offline FileCore big-directory formatting on 16 KiB aligned volumes from 16 MiB to 2 GiB. This profile uses 1 KiB sectors, 15-bit IDs and 16 KiB allocation groups. It supports 32 regular files with 1–27 byte ASCII names in a single 2 KiB root directory. Updates preserve both allocated generations until the replacement directory is durable. Explicit recovery reconciles the secondary map and reclaims unreferenced groups using the checked primary map and directory. A damaged primary checksum blocks mutation.

Tests cover 512 and 4096 byte host transfers, five failed flushes on each relocation policy, interrupted renames, read-only remount, free-chain terminators, truncation and duplicate-map damage. The separate media job tests the packaged module with the Defragmenter. Old maps, arbitrary shared-fragment updates, torn directory sectors, original RISC OS write interchange and physical boot remain unverified.
