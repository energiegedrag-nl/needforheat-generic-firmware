#pragma once

#include <mutex>
#include <string>
#include <utility>
#include <vector>
#include <util/strings.hpp>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <util/coreink_display.hpp>
#include <util/screen_layout.hpp>

/**
 * E-ink screen of the M5Stack CoreInk (200x200, black and white).
 *
 * Every screen is drawn in a 1-bit off-screen buffer (5 KB) and sent to the panel in one go: no half-drawn
 * screens or shifted text. A different screen gets a full refresh (no ghosting); small changes, such as the
 * menu cursor or new measurement values, get a fast partial refresh, with a full refresh now and then
 * (util/refresh_policy.hpp; on the newer panel most refreshes are fast ones).
 * Layout: header bar, content, footer bar (design: "NeedForHeat e-ink GUI").
 */
class Screen
{
public:
	// The screens themselves are drawn by ScreenLayout (also used by the host renderer in test/host-render).
	using StepState = ScreenLayout::StepState;
	using Step = ScreenLayout::Step;
	using Status = ScreenLayout::Status;

	/** The one screen object of the device (one panel, one buffer, one refresh state); created on first use. */
	static Screen &Instance();

	Screen();
	Screen(const Screen &) = delete;
	Screen &operator=(const Screen &) = delete;

	/** Clear the screen (full refresh). */
	void Clear();

	/**
	 * Show a QR code with an optional text below it (e.g. the info QR).
	 *
	 * @param payload QR code payload.
	 * @param padding Minimum amount of white pixels around the QR code.
	 * @param text Optional text to show under the QR code.
	 */
	void DisplayQR(const std::string &payload, int padding, const std::string &text = "");

	/** Provisioning QR: the display name (e.g. "Woonkamermodule") in the header, the QR code, the service name below it
	 *  and the firmware version in the header. Only while the device is on. */
	void DisplayProvisioningQR(const std::string &payload, const std::string &deviceName,
							   const std::string &displayName, const std::string &version);

	/** Not paired and switched off: a QR code with a link to the manual and the app. An e-ink screen keeps its image
	 *  after the power is cut, so the pairing code must not stay on it (transport, storage). */
	void DisplaySwitchedOffQR(const std::string &url, const std::string &displayName, const std::string &version);

	/** Progress screen: a list of steps, a message below them and a footer. */
	void DisplaySteps(const std::string &title, const std::string &titleRight, const std::vector<Step> &steps,
					  const std::string &message, const std::string &footer);

	/** Message screen, e.g. an error with the next step. Paragraphs are wrapped. */
	void DisplayMessage(const std::string &title, const std::vector<std::string> &paragraphs,
						const std::string &footer);

	/**
	 * Overview screen. Repeated calls with the same layout use a fast refresh.
	 * Skipped while a menu is in use (drawn less than MENU_IDLE_S seconds ago and not closed with CloseMenu()),
	 * so a measurement does not replace the menu under someone's fingers.
	 */
	void DisplayStatus(const Status &status);

	void SetInfoQRDetails(const std::string &payload, int padding, const std::string &text = "");

	/** Show the info QR; does nothing if no details were set. */
	void DisplayInfoQR();

	/**
	 * Display a menu. Moving the highlight within the same menu uses a fast refresh.
	 *
	 * @param lines first item: title, last item: back.
	 * @param highlightedLine index of the highlighted item.
	 */
	void DrawMenu(std::vector<std::string> lines, int highlightedLine);

	/**
	 * The menu was left on purpose ("terug" or time-out): the next DisplayStatus() draws again at once. Without this,
	 * "terug" in the top menu did nothing, because DisplayStatus() still saw a menu in use (20-11).
	 */
	void CloseMenu();

	/**
	 * Wait until the panel has finished refreshing and put it to sleep; call before cutting power, so the image
	 * stays sharp. If the power stays on (e.g. on USB), the next screen wakes the panel up again.
	 */
	void PrepareForPowerOff();

	/** The next image stays while the module is switched off: draw it with a full refresh. Call before drawing it. */
	void NextImageStays();

private:
	static constexpr int MENU_IDLE_S = 120;

	enum class Refresh
	{
		Full,
		Fast
	};

	void Push(const std::string &screenKey, bool overview = false);

	// Storage for Info QR.
	static std::string s_infoURL;
	static std::string s_infoText;
	static int s_infoPadding;

	CoreInkDisplay e_ink_display;
	LGFX_Sprite m_canvas;
	bool m_asleep = false; // panel put to sleep by PrepareForPowerOff(); woken up by the next Push()
	int m_fastRefreshes = 0;
	bool m_nextStays = false; // set by NextImageStays(), cleared by the next Push()
	TickType_t m_lastMenuTick = 0;
	bool m_menuOpen = false; // set by DrawMenu(), cleared by CloseMenu()
	std::string m_screenKey; // identifies the layout on screen, to choose between a full and a fast refresh
	std::recursive_mutex m_mutex;
};
