// SPDX-License-Identifier: MPL-2.0
// Copyright © 2020 Skyline Team and Contributors

#include <cstring>
#include <cstdint>
#include <limits>

#include "zbic.h"

#define ZSTD_ZBIC_SUPPORT 1
#define ZSTDLIB_VISIBLE static
#define ZSTDLIB_HIDDEN static
#define ZSTDERRORLIB_VISIBLE static
#define ZSTDERRORLIB_HIDDEN static
#undef ZSTD_MULTITHREAD

#if defined(__ANDROID__)
#undef _GNU_SOURCE
#endif

#include "third_party/zbic/zstd.h"
#define g_ZSTD_threading_useless_symbol g_ZSTD_zbic_threading_useless_symbol
#include "third_party/zbic/zstd.c"
#undef g_ZSTD_threading_useless_symbol

namespace skyline::loader {

bool IsZBIC(const void *src, std::size_t srcSize) {
    if (src == nullptr || srcSize < sizeof(std::uint32_t)) {
        return false;
    }

    std::uint32_t magic{};
    std::memcpy(&magic, src, sizeof(magic));
    return magic == 0x4349425A; // "ZBIC", little-endian
}

int DecompressZBIC(void *dst, std::size_t dstSize, const void *src, std::size_t srcSize) {
    if (dst == nullptr || src == nullptr || dstSize == 0 || srcSize == 0 ||
        dstSize > static_cast<std::size_t>(std::numeric_limits<int>::max()) ||
        srcSize > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return -1;
    }

    const std::size_t result = ZSTD_decompress(dst, dstSize, src, srcSize);
    if (ZSTD_isError(result) ||
        result > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return -1;
    }

    return static_cast<int>(result);
}

} // namespace skyline::loader
