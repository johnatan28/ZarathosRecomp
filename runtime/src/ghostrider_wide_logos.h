#pragma once

#include <cstdint>
#include <string_view>

namespace ghostrider_wide_logos
{
    // Exact RAD paths observed on the verified NTSC-U ELF. Neither suffixes nor
    // dimensions alone distinguish a non-anamorphic logo from a wide movie.
    class Playback
    {
    public:
        constexpr bool opened(std::string_view name, uint32_t handle) noexcept
        {
            if (handle < 0x80001000u || handle > 0x80FFE000u || (handle & 0xFFFu) != 0u)
                return false;
            constexpr std::string_view directory = "cdrom0:\\DATA\\MOVIES\\";
            if (!name.starts_with(directory))
                return false;
            name.remove_prefix(directory.size());
            if (name != "MARVEL.BIK;1" && name != "SONY.BIK;1" &&
                name != "2KLOGO.BIK;1" && name != "CLIMAX.BIK;1")
                return false;
            m_handle = handle;
            return true;
        }

        constexpr bool closed(uint32_t handle) noexcept
        {
            if (!active() || m_handle != handle)
                return false;
            m_handle = 0u;
            return true;
        }

        constexpr bool active() const noexcept { return m_handle != 0u; }

    private:
        uint32_t m_handle = 0u;
    };
}
