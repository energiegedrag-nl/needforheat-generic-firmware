#include <util/epd_panel_d67.hpp>

#include <cstring>
#include <new>

#include <esp_log.h>

namespace
{
	constexpr const char *TAG = "Display";

	// SSD1681 commands.
	constexpr uint8_t CMD_ACTIVATE = 0x20;
	constexpr uint8_t CMD_UPDATE_CONTROL_1 = 0x21;
	constexpr uint8_t CMD_UPDATE_CONTROL_2 = 0x22;
	constexpr uint8_t CMD_WRITE_NEW = 0x24;
	constexpr uint8_t CMD_WRITE_PREVIOUS = 0x26;
	constexpr uint8_t CMD_BORDER = 0x3C;
	constexpr uint8_t CMD_RAM_X_RANGE = 0x44;
	constexpr uint8_t CMD_RAM_Y_RANGE = 0x45;
	constexpr uint8_t CMD_RAM_X = 0x4E;
	constexpr uint8_t CMD_RAM_Y = 0x4F;

	// CMD_UPDATE_CONTROL_1: use the previous image, or take it as all zero (a full refresh does not need it).
	constexpr uint8_t PREVIOUS_USED = 0x00;
	constexpr uint8_t PREVIOUS_BYPASSED = 0x40;
	// CMD_UPDATE_CONTROL_2: clock and analog on, read the temperature, waveform, show.
	constexpr uint8_t SHOW_FULL = 0xF7; // display mode 1 (flashes), then analog and clock off
	// Display mode 2 (drives the differences only), then analog and clock off, as in SHOW_FULL. Not 0xFC, which leaves
	// the high voltage on: setSleep() of LovyanGFX does not switch it off (it writes 0x22, but no 0x20 to carry it
	// out), so the power was cut with the voltage still on the panel and the image turned grey (29-12-2026).
	constexpr uint8_t SHOW_FAST = 0xFF;
	constexpr uint8_t BORDER_FULL = 0x05;
	constexpr uint8_t BORDER_KEEP = 0x80;

	constexpr uint32_t MAX_WAIT_MS = 6000; // a full refresh takes about 2 s, longer in the cold
} // namespace

bool EpdPanelD67::init(bool use_reset)
{
	m_previousKnown = false;
	return Panel_GDEW0154D67::init(use_reset);
}

void EpdPanelD67::setSleep(bool sleep)
{
	if (sleep)
		waitDisplay(); // the wait in the base class gives up after 2 s
	else
		m_previousKnown = false; // the memories are lost in deep sleep
	Panel_GDEW0154D67::setSleep(sleep);
}

void EpdPanelD67::waitDisplay()
{
	const uint32_t start = lgfx::millis();
	do
		Panel_GDEW0154D67::waitDisplay();
	while (displayBusy() && lgfx::millis() - start < MAX_WAIT_MS);
}

void EpdPanelD67::WriteImage(uint8_t command, const uint8_t *image)
{
	const int stride = (_cfg.panel_width + 7) >> 3;
	const int lastRow = _cfg.panel_height - 1;
	_bus->writeCommand(CMD_RAM_X_RANGE, 8);
	_bus->writeData((stride - 1) << 8, 16);
	_bus->writeCommand(CMD_RAM_Y_RANGE, 8);
	_bus->writeData(lastRow << 16, 32);
	_bus->writeCommand(CMD_RAM_X, 8);
	_bus->writeData(0, 8);
	_bus->writeCommand(CMD_RAM_Y, 8);
	_bus->writeData(0, 16);

	_bus->writeCommand(command, 8);
	const size_t size = ImageSize();
	for (size_t i = 0; i < size; i++)
		_bus->writeData(image != nullptr ? image[i] : static_cast<uint8_t>(~_buf[i]), 8);
}

void EpdPanelD67::display(uint_fast16_t x, uint_fast16_t y, uint_fast16_t w, uint_fast16_t h)
{
	(void)x;
	(void)y;
	if ((w == 0 || h == 0) && _range_mod.empty())
		return; // nothing was drawn

	waitDisplay();
	const bool fast = getEpdMode() != lgfx::epd_mode_t::epd_quality;
	// Always the whole image: 5 KB per memory.
	WriteImage(CMD_WRITE_PREVIOUS, fast ? (m_previousKnown ? m_previous.get() : nullptr) : _buf);
	WriteImage(CMD_WRITE_NEW, _buf);
	_bus->writeCommand(CMD_BORDER, 8);
	_bus->writeData(fast ? BORDER_KEEP : BORDER_FULL, 8);
	_bus->writeCommand(CMD_UPDATE_CONTROL_1, 8);
	_bus->writeData(fast ? PREVIOUS_USED : PREVIOUS_BYPASSED, 8);
	_bus->writeCommand(CMD_UPDATE_CONTROL_2, 8);
	_bus->writeData(fast ? SHOW_FAST : SHOW_FULL, 8);
	_bus->writeCommand(CMD_ACTIVATE, 8);
	_bus->wait();
	ESP_LOGD(TAG, "%s refresh, previous image %s", fast ? "Fast" : "Full", m_previousKnown ? "known" : "not known");

	const size_t size = ImageSize();
	if (!m_previous)
		m_previous.reset(new (std::nothrow) uint8_t[size]);
	m_previousKnown = m_previous != nullptr;
	if (m_previousKnown)
		std::memcpy(m_previous.get(), _buf, size);

	_range_mod.top = INT16_MAX;
	_range_mod.left = INT16_MAX;
	_range_mod.right = 0;
	_range_mod.bottom = 0;
}
