#pragma once

#include <cstddef>
#include <cstdint>

/**
 * The "don't fragment" flag of outgoing IPv4 packets. lwIP leaves it off; phones and computers set it. Over the hotspot
 * of a phone on an IPv6-only mobile network, nearly all packets without the flag were lost (29-12-2026: 1 of 48 answered
 * against 48 of 48 with it, from a laptop on the same hotspot), so a module got Wi-Fi but could not reach the server.
 */
namespace DontFragment
{
    /**
     * Sets the flag in the IPv4 header at packet and corrects its checksum. Leaves alone what is not IPv4, has the flag
     * already, or is a fragment of a larger packet. Returns whether the packet was changed.
     */
    inline bool SetFlag(uint8_t *packet, size_t length)
    {
        constexpr uint8_t DF = 0x40;
        if (packet == nullptr || length < 20 || (packet[0] >> 4) != 4)
            return false;
        if ((packet[6] & 0x7F) != 0 || packet[7] != 0) // DF, more fragments, or an offset
            return false;
        packet[6] |= DF;
        // RFC 1624: HC' = ~(~HC + ~m + m'), with m the old and m' the new 16-bit word.
        const uint16_t before = static_cast<uint16_t>((packet[6] & ~DF) << 8);
        const uint16_t after = static_cast<uint16_t>(packet[6] << 8);
        uint32_t sum = static_cast<uint16_t>(~((packet[10] << 8) | packet[11]));
        sum += static_cast<uint16_t>(~before);
        sum += after;
        while (sum >> 16)
            sum = (sum & 0xFFFF) + (sum >> 16);
        const uint16_t checksum = static_cast<uint16_t>(~sum);
        packet[10] = static_cast<uint8_t>(checksum >> 8);
        packet[11] = static_cast<uint8_t>(checksum);
        return true;
    }
} // namespace DontFragment
