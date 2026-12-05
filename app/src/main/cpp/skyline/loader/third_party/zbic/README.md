# Third-party notices

## Zstandard with Nintendo ZBIC decoding

- Source: https://github.com/kinnay/zbic
- Pinned source revision: 11b08f2712264bbed731545085cbd9702096ceb7
- Decoder version: Zstandard 1.5.7, modified to decode Nintendo's ZBIC FSE tables.
- The vendored `zstd.c`, `zstd.h`, and `zstd_errors.h` retain their upstream copyright and dual-license notices. This distribution selects the BSD-3-Clause license option for those files; see `LICENSE` in this directory.

The ZBIC decoder sources were copied from the pinned ZBIC project revision. The Python package wrapper and its GPLv2 license are not included.
