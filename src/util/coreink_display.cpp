#include <util/coreink_display.hpp>

#include <driver/gpio.h>
#include <driver/spi_common.h>
#include <esp_log.h>

namespace
{
	constexpr const char *TAG = "Display";

	constexpr int PIN_MOSI = GPIO_NUM_23; // also reads (3-wire SPI)
	constexpr int PIN_MISO = GPIO_NUM_34;
	constexpr int PIN_SCLK = GPIO_NUM_18;
	constexpr int PIN_DC = GPIO_NUM_15;
	constexpr int PIN_CS = GPIO_NUM_9;
	constexpr int PIN_RST = GPIO_NUM_0;
	constexpr int PIN_BUSY = GPIO_NUM_4;

	constexpr int DETECT_ATTEMPTS = 5;

	lgfx::Bus_SPI::config_t BusConfig()
	{
		lgfx::Bus_SPI::config_t config;
		config.spi_host = SPI3_HOST;
		config.spi_mode = 0;
		config.spi_3wire = true;
		config.use_lock = true;
		config.pin_mosi = PIN_MOSI;
		config.pin_miso = PIN_MISO;
		config.pin_sclk = PIN_SCLK;
		config.pin_dc = PIN_DC;
		return config;
	}

	/** A panel in deep sleep does not answer, so always reset it first. The image stays. */
	void ResetPanel()
	{
		lgfx::gpio_hi(PIN_RST);
		lgfx::pinMode(PIN_RST, lgfx::pin_mode_t::output);
		lgfx::gpio_lo(PIN_RST);
		lgfx::delay(3);
		lgfx::gpio_hi(PIN_RST);
		lgfx::delay(11);
	}

	uint32_t ReadRegister(lgfx::Bus_SPI &bus, uint8_t reg)
	{
		bus.beginTransaction();
		lgfx::gpio_hi(PIN_CS);
		bus.writeCommand(0, 8); // clocks without chip select
		bus.wait();
		lgfx::gpio_lo(PIN_CS);
		bus.writeCommand(reg, 8);
		bus.beginRead(0);
		uint32_t value = 0;
		for (int i = 0; i < 4; i++)
			value |= (bus.readData(8) & 0xFF) << (8 * i);
		bus.endTransaction();
		lgfx::gpio_hi(PIN_CS);
		return value;
	}

	template <typename PanelT>
	lgfx::Panel_Device *Configure(PanelT &panel, lgfx::Bus_SPI &bus)
	{
		auto config = panel.config();
		config.panel_width = 200;
		config.panel_height = 200;
		config.pin_cs = PIN_CS;
		config.pin_rst = PIN_RST;
		config.pin_busy = PIN_BUSY;
		panel.config(config);
		panel.bus(&bus);
		return &panel;
	}
} // namespace

EpdPanelId::Panel CoreInkDisplay::Detect()
{
	lgfx::gpio_hi(PIN_CS);
	lgfx::pinMode(PIN_CS, lgfx::pin_mode_t::output);

	lgfx::Bus_SPI bus;
	auto config = BusConfig();
	config.freq_write = 8000000;
	config.freq_read = 8000000;
	config.dma_channel = 0; // no DMA while detecting: a release does not undo the channel selection
	bus.config(config);
	bus.init();

	auto type = EpdPanelId::Panel::Unknown;
	for (int i = 0; i < DETECT_ATTEMPTS && type == EpdPanelId::Panel::Unknown; i++)
	{
		ResetPanel();
		uint32_t d67 = ReadRegister(bus, EpdPanelId::REGISTER_D67);
		uint32_t m09 = ReadRegister(bus, EpdPanelId::REGISTER_M09);
		type = EpdPanelId::Identify(d67, m09);
		// The raw values are worth a line in the log: another production lot may give others.
		ESP_LOGI(TAG, "Panel registers: 2F=%08lx 70=%08lx", (unsigned long)d67, (unsigned long)m09);
	}
	ResetPanel(); // leave nothing behind of the command that the other panel does not know
	bus.release();
	return type;
}

bool CoreInkDisplay::init_impl(bool use_reset, bool use_clear)
{
	(void)use_reset; // Detect() has reset the panel
	m_type = Detect();

	auto config = BusConfig();
	config.freq_write = 40000000;
	config.freq_read = 16000000;
	config.dma_channel = SPI_DMA_CH_AUTO;
	m_bus.config(config);

	switch (m_type)
	{
	case EpdPanelId::Panel::GDEY0154D67:
		ESP_LOGI(TAG, "Panel GDEY0154D67");
		setPanel(Configure(m_panelD67, m_bus));
		break;
	case EpdPanelId::Panel::GDEW0154M09:
		ESP_LOGI(TAG, "Panel GDEW0154M09");
		setPanel(Configure(m_panelM09, m_bus));
		break;
	default:
		ESP_LOGE(TAG, "Unknown panel; using the driver of the GDEW0154M09.");
		setPanel(Configure(m_panelM09, m_bus));
		break;
	}
	_board = lgfx::board_t::board_M5StackCoreInk;
	return LGFX_Device::init_impl(false, use_clear);
}
