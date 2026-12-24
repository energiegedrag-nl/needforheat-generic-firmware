#pragma once

#define LGFX_USE_V1
#include <LovyanGFX.hpp>

#include <util/epd_panel_d67.hpp>
#include <util/epd_panel_id.hpp>

/**
 * The e-ink display of the M5Stack CoreInk, with either of the two panels it was sold with. Replaces the autodetection
 * of LovyanGFX, which does not know the newer panel in a CoreInk (no image at all).
 */
class CoreInkDisplay : public lgfx::LGFX_Device
{
public:
	EpdPanelId::Panel PanelType() const { return m_type; }

protected:
	bool init_impl(bool use_reset, bool use_clear) override;

private:
	EpdPanelId::Panel Detect();

	EpdPanelId::Panel m_type = EpdPanelId::Panel::Unknown;
	lgfx::Bus_SPI m_bus;
	// Only the one that is in the device allocates its frame buffer (in init).
	lgfx::Panel_GDEW0154M09 m_panelM09;
	EpdPanelD67 m_panelD67;
};
