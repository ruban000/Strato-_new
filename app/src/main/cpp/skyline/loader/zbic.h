// SPDX-License-Identifier: MPL-2.0
// Copyright © 2020 Skyline Team and Contributors

#pragma once

#include <cstddef>

namespace skyline::loader {
    [[nodiscard]] bool IsZBIC(const void *src, std::size_t srcSize);
    [[nodiscard]] int DecompressZBIC(void *dst, std::size_t dstSize, const void *src, std::size_t srcSize);
}
