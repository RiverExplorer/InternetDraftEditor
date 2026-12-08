# libxml2 static libs for the MinGW Qt apps (DocEditor, ProtocolEditor)

Extract this zip into `D:\Unreal\RiverStudio\RelatedProjects\` so that
`include\` and `lib\` merge with the existing picoquic layout there.

## Contents

Headers (identical in both MSYS2 environments):

- `include\libxml2\libxml\*.h` — libxml2 2.15.4, 46 headers, including
  `relaxng.h` (the RelaxNG validation API used for goal #2).
- `include\zlib.h`, `zconf.h` — zlib 1.4
- `include\iconv.h`, `libcharset.h`, `localcharset.h` — libiconv 1.19.1

Libraries:

- `lib\libxml2.a` — UCRT64 build. This is the expected match: the Qt
  llvm-mingw kit defaults to the Universal CRT.
- `lib\libz.a`, `lib\libiconv.a` — byte-identical in both environments.
- `lib\libcharset.a` — only needed if the link asks for `-lcharset`.
- `lib-mingw64-msvcrt\libxml2.a` — fallback: the MSVCRT (mingw64) build
  of libxml2. Only libxml2 differs between the two environments. If the
  link fails with C-runtime complaints, swap this file in for
  `lib\libxml2.a`.

Source: MSYS2 packages `mingw-w64-ucrt-x86_64-{libxml2-2.15.4-3,
libiconv-1.19.1-1, zlib-1.4-2}` and `mingw-w64-x86_64-libxml2-2.15.4-3`,
from https://repo.msys2.org/mingw/ — headers and static archives only,
no DLLs, no executables. Verified: archives contain Intel amd64 COFF
objects; `xmlRelaxNGParse` is declared in `relaxng.h`.

## Linking (qmake)

From a `.pro` file at `RelatedProjects\CoOp\<App>\`:

```
INCLUDEPATH += $$PWD/../../include/libxml2 $$PWD/../../include
LIBS += -L$$PWD/../../lib -lxml2 -lz -liconv -lbcrypt
DEFINES += LIBXML_STATIC
```

Notes:

- `LIBXML_STATIC` is required: without it the headers assume a DLL.
- `-lbcrypt` is a Windows system library; no file is shipped for it.
- No LZMA: this libxml2 build has no lzma support (its package
  metadata lists only iconv and zlib), so no `liblzma.a` is needed.
- `-lws2_32` is not in the package's link line either; add it only if
  the link reports missing socket symbols.
