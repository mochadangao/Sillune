# LZMA SDK 26.04 (decoder subset)

Upstream: https://www.7-zip.org/sdk.html
Archive: lzma2604.7z
SHA-256: bd98058d0e12c5da970dd4e5e1d8fa24f2d704914d96e69c28f92ed45421a439

Unmodified upstream files copied from `C/`:

- 7z.h, 7zTypes.h, 7zVersion.h, Compiler.h, Precomp.h, CpuArch.h
- 7zAlloc.c, 7zAlloc.h, 7zArcIn.c, 7zBuf.c, 7zBuf.h
- 7zCrc.c, 7zCrc.h, 7zCrcOpt.c, 7zDec.c, 7zStream.c
- Bcj2.c, Bcj2.h, Bra.c, Bra.h, Bra86.c, BraIA64.c
- Delta.c, Delta.h, LzmaDec.c, LzmaDec.h, Lzma2Dec.c, Lzma2Dec.h
- CpuArch.c

The encoder files, file-stream helpers, AES/DLL helpers and the optional
PPMd decoder are not included. PPMd is disabled in 7zDec.c by default
(`Z7_PPMD_SUPPORT` is not defined), so these sources cover the methods
used by the Sillune music-runtime archive: LZMA2, LZMA, BCJ2, BCJ, Delta
and ARM64 branch conversion.

The runtime maps the downloaded archive read-only and extracts files with
`SzArEx_Open`/`SzArEx_Extract`; every file CRC is checked by the SDK, and
the extracted tree is then verified against `runtime-inventory.json`.
