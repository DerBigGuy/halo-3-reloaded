#ifndef PLATFORM_VARIANT_LAYOUT_H
#define PLATFORM_VARIANT_LAYOUT_H

#if !defined(_XBOX) || defined(__clang__)
#include "game/game_variant.h"
#include "saved_games/saved_game_files_blf_variant.h"

// Game options contain a live C++ object. Saved rules reserve a 32-bit word
// in its place. The words are local to the process and never identify rules.
namespace variant_layout
{
    constexpr long k_disk_slot = 4;
    constexpr long k_live_slot = offsetof(c_game_variant, m_checksum) - offsetof(c_game_variant, variant_storage);
    constexpr long k_shift = k_live_slot - k_disk_slot;
    static_assert(k_live_slot == sizeof(void *), "variant dispatch slot");
    static_assert(offsetof(c_game_variant, flags) == 0x104 + k_shift, "team flags");
    static_assert(sizeof(c_game_variant) == 0x264, "embedded variant extent");
    static_assert(0x230 + k_shift <= sizeof(c_game_variant::variant_storage), "largest active variant fits");

    inline const char *fields(const c_game_variant *variant) { return variant->variant_storage + k_live_slot; }
    inline char *fields(c_game_variant *variant) { return variant->variant_storage + k_live_slot; }

#ifdef HALO3_64BIT
    static_assert(sizeof(s_blf_game_variant_payload::reserved_vtable_slot) == k_disk_slot, "saved dispatch slot");

    // PC films retain the native offsets of the surrounding game options.
    // Write a blank word without modifying the live object or copying 64 KiB.
    template<typename Writer>
    bool write_film_header(const void *header, long size, const c_game_variant &variant, Writer write)
    {
        const char *start = static_cast<const char *>(header);
        const long prefix = (long)(variant.variant_storage - start);
        const char blank[k_live_slot] = {};
        if (prefix < 0 || prefix > size - k_live_slot)
            return false;
        return write(start, prefix) && write(blank, k_live_slot) &&
               write(start + prefix + k_live_slot, size - prefix - k_live_slot);
    }
#endif
}
#endif
#endif
