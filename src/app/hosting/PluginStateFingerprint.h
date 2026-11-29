#pragma once

#include <cstddef>
#include <cstdint>

namespace dishsoap::plugin_sandbox
{
    // Stable FNV-1a fingerprint for opaque state blobs. This is change
    // detection, not authentication; keeping it tiny makes fallback polling
    // independent of optional crypto modules.
    inline std::uint64_t fingerprintState (const void* data, std::size_t bytes) noexcept
    {
        constexpr std::uint64_t offset = 14695981039346656037ull;
        constexpr std::uint64_t prime = 1099511628211ull;
        auto hash = offset;
        const auto* source = static_cast<const std::uint8_t*> (data);
        for (std::size_t index = 0; index < bytes; ++index)
        {
            hash ^= source[index];
            hash *= prime;
        }
        return hash;
    }
}
