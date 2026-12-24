#pragma once

#define LGFX_USE_V1
#include <LovyanGFX.hpp>

#include <memory>

/**
 * The newer panel of the CoreInk (GDEY0154D67, controller SSD1681) without the flashing of LovyanGFX's driver.
 *
 * The controller has two image memories: the new image (0x24) and, for a fast refresh, the previous one (0x26); it
 * drives the pixels that differ. LovyanGFX does not write the previous image, so for a correct result it first shows
 * the whole image inverted, at every change to the fast mode and after every wake: a black flash each time.
 *
 * Here the previous image is always written. After a start it is not known (the power was off, the screen kept its
 * image); then its inverse is written: every pixel is driven once towards its colour, which does not show for the
 * pixels that have that colour already. That leaves slightly more ghosting, so RefreshPolicy asks for a full refresh
 * now and then.
 */
class EpdPanelD67 : public lgfx::Panel_GDEW0154D67
{
public:
	bool init(bool use_reset) override;
	void setSleep(bool sleep) override;
	void waitDisplay() override;
	void display(uint_fast16_t x, uint_fast16_t y, uint_fast16_t w, uint_fast16_t h) override;

private:
	size_t ImageSize() const { return ((_cfg.panel_width + 7) >> 3) * _cfg.panel_height; }
	/** Write the whole image to one of the two memories; a null pointer writes the inverse of the new image. */
	void WriteImage(uint8_t command, const uint8_t *image);

	std::unique_ptr<uint8_t[]> m_previous;
	bool m_previousKnown = false;
};
