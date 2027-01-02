#pragma once

#include <switch.h>

#include <cstddef>
#include <span>

namespace sphaira {

constexpr std::size_t NacpLanguageEntryCount = 16;

// libnx fdf3c870 renamed NacpStruct::lang to NacpStruct::lang_data.lang.
// The language-data block remains the first 0x3000 bytes of the binary NACP
// layout in both versions, so use that stable layout instead of either member
// name. Compressed HOS 21 language data must still be normalized before these
// entries are read.
static_assert(sizeof(NacpLanguageEntry) * NacpLanguageEntryCount == 0x3000);
static_assert(offsetof(NacpStruct, isbn) == 0x3000);

inline auto NacpLanguageEntries(NacpStruct& nacp) noexcept
    -> std::span<NacpLanguageEntry, NacpLanguageEntryCount> {
    return std::span<NacpLanguageEntry, NacpLanguageEntryCount>{
        reinterpret_cast<NacpLanguageEntry*>(&nacp), NacpLanguageEntryCount};
}

inline auto NacpLanguageEntries(const NacpStruct& nacp) noexcept
    -> std::span<const NacpLanguageEntry, NacpLanguageEntryCount> {
    return std::span<const NacpLanguageEntry, NacpLanguageEntryCount>{
        reinterpret_cast<const NacpLanguageEntry*>(&nacp), NacpLanguageEntryCount};
}

// The compressed title block of HOS 21, which released libnx (4.12.0) does not name yet.
struct NacpCompressedTitles {
    u16 buffer_size;
    u8 buffer[0x2FFE];
};
static_assert(sizeof(NacpCompressedTitles) == 0x3000);

inline auto NacpCompressed(const NacpStruct& nacp) noexcept -> const NacpCompressedTitles& {
    return reinterpret_cast<const NacpCompressedTitles&>(nacp);
}

// TitlesDataFormat: 1 when the title block is compressed.
constexpr std::size_t NacpTitlesDataFormatOffset = 0x3215;
static_assert(offsetof(NacpStruct, required_network_service_license_on_launch) == 0x3213);
static_assert(offsetof(NacpStruct, neighbor_detection_client_configuration) == 0x3218);

inline auto NacpTitlesDataFormat(NacpStruct& nacp) noexcept -> u8& {
    return reinterpret_cast<u8*>(&nacp)[NacpTitlesDataFormatOffset];
}

} // namespace sphaira
