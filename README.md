# Filesystem-ADFS

## Offline engineering handbook

The [Acorn ADFS handbook](docs/ADFS.pdf) explores **FileCore maps and indirect addresses**. Its 38 pages include a worked image, annotated source, field tables, I/O traces, recovery exercises and a linked index.

The lab pins the provider source at [8c870371286a](https://github.com/Infiltrator-Projects/Filesystem-ADFS/tree/8c870371286ad05f9659c3073ec6ecd266dab2b3). It exercises the stated geometry. The project’s qualification limits still apply.

Save the original PDF and extract the attached `workshop.zip`. With the Linux development tools listed in the lab, run these commands from the checkout root using a fresh study directory.

```sh
mkdir study
pdfdetach -save 1 -o study/workshop.zip docs/ADFS.pdf
cd study
unzip -q workshop.zip
sh run.sh
python3 construct.py empty
python3 construct.py example
cmp example.img specimen.img
```

The Python constructors use the recorded sector placements for this example. The separate compiled exercise calculates the layout through the formatter. Both work on new regular files without network access. See `START.txt` and `ORIGIN` in the attachment for prerequisites and source revisions.

## Mandatory original operating-system compatibility

**Modern implementation; original filesystem behaviour; complete native compatibility.** This is a binding engineering requirement for this provider, not a claim that qualification is already complete.

- The authoritative target is the original on-disk format and the original operating system(s) for each supported historical version and variant. Use original specifications, manuals, reference implementations and observed original-system behaviour; a modern driver or utility is an independent oracle, not a substitute for the original system.
- Media created or modified by the Common V2 provider must be recognised and usable by the original system, and original-system media must be usable by the provider. Verify bidirectional creation, reading, writing, modification, remounting and native checking/repair wherever applicable. For non-file formats, apply the equivalent native lifecycle and semantics.
- Preserve native signatures, structures, allocation rules, metadata, names, limits, feature flags, ordering, recovery semantics and variant boundaries. Implement every applicable original feature; do not invent unsupported features or silently substitute another format. Default to the original-compatible profile; later legitimate native variants must be explicitly selected where necessary.
- Better algorithms, caching, memory management, indexing, allocation and defragmentation are encouraged only when their externally observable behaviour and resulting media remain fully compatible. No private on-disk journals, reserved-field markers, proprietary extensions or modernised format semantics. Do not consume reserved space contrary to original rules.
- The production implementation remains the canonical Common V2 shared object; no kernel VFS/FUSE, external formatter or alternate production engine may substitute for it. External implementations may be used as independent test oracles only.
- Qualification must include original-system interoperability on genuine hardware or an authentic original OS running in emulation/virtualisation, including both media origins, native limits and variants, and applicable native recovery/maintenance. Record OS/version, geometry, exact source revision, operations, evidence and limitations. Modern-tool exchange, internal tests, packaging, and publication are separate evidence; none alone establishes original-system parity. Never weaken tests or report unsupported operations as successful.
- Treat any discovered incompatibility as a defect, even after a stable release. Keep implementation completion, original-system interoperability and release status distinct; explicitly record unverified scope and do not claim full compatibility before it is demonstrated.


[v0.1.1 runtime release](https://github.com/Infiltrator-Projects/Filesystem-ADFS/releases/tag/v0.1.1) is published with the amd64 DEB and native RUN. Published release scope is distinct from subsequent main-branch changes and further qualification.

> **Provider format boundary.** FileCore new-map standard-directory and big-directory layouts belong to the same ADFS provider. Geometry, map layout and directory mode must be selected from native structures; no separate big-directory provider is required. Old-map ADFS remains outside the current reader scope.

## 1. Purpose and format scope

Acorn Advanced Disc Filing System (ADFS). This repository is the designated independent implementation home for InfiltratorOS. Common V2 provider for FileCore new-map media with bounded offline updates.

## 2. On-disk architecture and invariants

Disc records establish geometry; allocation-map zones describe fragments; F/F+ directory formats and indirect disc addresses require separate decoding. RISC OS metadata must not be discarded or reinterpreted as Unix permissions. The initial reader implements the subset described below.

## 3. Common V2 implementation and capabilities

Native FileCore new-map reader with bounded allocation fragments and free chains, zone and directory checksums, E/F and E+/F+ directories, shared fragments, nested files and measured free space. The checksummed map supplies disc identity and root length. Hosted and import-free freestanding builds share the native engine and export `infiltrator_filesystem_api_v2`.

## 4. Integrity, mutation, allocation and recovery

The provider reports whole-partition allocation and file extents through Common V2. The E/F and E+/F+ tests cover fragmented and shared objects. 

Version 0.2 adds offline FileCore big-directory formatting on 16 KiB aligned volumes from 16 MiB to 2 GiB. This profile uses 1 KiB sectors, 15-bit IDs and 16 KiB allocation groups. It supports 32 regular files with 1–27 byte ASCII names in a single 2 KiB root directory. Updates preserve both allocated generations until the replacement directory is durable. Explicit recovery reconciles the secondary map and reclaims unreferenced groups using the checked primary map and directory. A damaged primary checksum blocks mutation.

Tests cover 512 and 4096 byte host transfers, five failed flushes on each relocation policy, interrupted renames, read-only remount, free-chain terminators, truncation and duplicate-map damage. The separate media job tests the packaged module with the Defragmenter. Old maps, arbitrary shared-fragment updates, torn directory sectors, original RISC OS write interchange and physical boot remain unverified.

## 5. Build, installation and release

The generic AMD64 DEB installs `/System/Libraries/Filesystems/ADFS.so` and `/System/Resources/Manuals/Filesystems/ADFS.pdf`. The native RUN rebuilds from pinned source. `make check` tests the hosted carrier and freestanding image.

## 6. Qualification and limitations

[Passing exact-revision CI](https://github.com/Infiltrator-Projects/Filesystem-ADFS/actions/runs/45972969338) at `e2d325572dcbfcc53d7046fb4f0c56cd3d92a80b`. Constructed fixtures and independently sourced physical Acorn E, E+, F and F+ images pass through both builds with 512/4096-byte host sectors; whole-image hashes remain unchanged. Old maps, non-ASCII names, independent payload oracle comparison and signed boot remain unqualified.

## 7. Technical references and provenance

- [Technical reference (PDF)](docs/ADFS.pdf), [editable reference](docs/ADFS-TECHNICAL-REFERENCE.md) and [PDF page source](docs/ADFS.pdfstreams) — one original-format technical reference; not an operational manual.

- [Pinned central source baseline](https://github.com/Infiltrator-Projects/Filesystems/tree/101026021d9088d80b7f0f472d9061f0e2c688a3/native/filesystems/adfs)
- [Native design](native/filesystems/adfs/DESIGN.md)
- [Migration and qualification plan](MIGRATION_STATUS.md)
- [Project philosophy](docs/PHILOSOPHY.md)
- [Common ABI](https://github.com/Infiltrator-Projects/Libraries)

Preserve inherited notices and licences on source extraction; new project-authored code uses GPL-3.0-or-later. Runtime publication is recorded above; broader media support remains pending. Central code or test results are not evidence of an independent provider.
