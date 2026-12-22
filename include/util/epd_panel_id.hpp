#pragma once

#include <cstdint>

/**
 * Which e-ink panel a M5Stack CoreInk has, from two registers read over SPI (4 bytes, first byte lowest, no dummy
 * bits). Header-only and without ESP-IDF, so it is tested on the PC (test/host).
 *
 * M5Stack changed the panel on 2024-10-25 (docs.m5stack.com/en/core/CoreInk). The values are those of M5Stack's own
 * library (M5GFX, src/board_detect/m5, MIT licence). LovyanGFX 1.3.1 knows only one lot of the old panel.
 */
namespace EpdPanelId
{
	enum class Panel
	{
		Unknown,
		GDEW0154M09, // until October 2024
		GDEY0154D67, // since then; the driver in LovyanGFX is called Panel_GDEW0154D67
	};

	constexpr uint8_t REGISTER_D67 = 0x2F; // status bits
	constexpr uint8_t REGISTER_M09 = 0x70; // revision

	/** d67: what REGISTER_D67 gave; m09: what REGISTER_M09 gave. */
	constexpr Panel Identify(uint32_t d67, uint32_t m09)
	{
		if (d67 == 0x00010001u)
			return Panel::GDEY0154D67;
		// The second byte differs between production lots: 0x00F00000 and 0x00F01600.
		if ((m09 & 0xFFFF00FFu) == 0x00F00000u)
			return Panel::GDEW0154M09;
		return Panel::Unknown;
	}
} // namespace EpdPanelId
