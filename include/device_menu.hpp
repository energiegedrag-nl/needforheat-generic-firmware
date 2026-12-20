#pragma once

#include <functional>
#include <string>
#include <vector>

/**
 * The device menu on the dial (wheel) of the M5Stack CoreInk, after provisioning.
 *
 * Press the dial on the overview: a menu with Smartphones (with presence detection), Status, Batterij, Batterijpiep,
 * Nu meten, Scherm verversen, Info, items of the device firmware, Wifi opnieuw, Uitzetten, Herstarten and terug. Up
 * and down move, a press chooses; Wifi opnieuw, Uitzetten and Herstarten ask for confirmation. Two minutes without the
 * dial: back to the overview.
 * On battery the module does not switch off while the dial is in use: it waits until 30 s after the last turn or
 * press, then shows the overview and switches off.
 *
 * Once the menu is started, the other buttons only open it: the power button and the button on top, briefly or held
 * (GenericESP32Firmware). Before that (not provisioned yet, no menu) they keep their long presses: the power button held
 * for 10 s switches off, the button on top held for 10 s resets Wi-Fi.
 *
 * Without a working screen: hold the dial pressed for 10 s to restart (a full screen refresh follows).
 *
 * The menu owns the three dial buttons (GPIO 37, 38, 39); the presence detection control panel is one of its
 * submenus (ControlPanel). On other boards these functions do nothing.
 */
namespace DeviceMenu
{
    /** Register the dial and start the menu (once, after provisioning). */
    void Start();

    /** True once Start() ran: the menu can be opened (false on boards without the dial). */
    bool IsStarted();

    /**
     * An item of the device firmware, shown before "Wifi opnieuw" (call before or after Start()). The action runs in
     * the menu task; when it returns, the overview is shown again.
     */
    void AddItem(const std::string &label, std::function<void()> action);

    /** An extra line on the Status page, e.g. the CO₂ calibration of the living room module (short: about 20 chars). */
    void AddStatusLine(std::function<std::string()> line);

    /**
     * A submenu that handles the dial itself while it is open (used by the presence detection control panel for
     * "Smartphones"). enter() opens it; up/press/down get the dial; when it is done it calls SubmenuDone().
     */
    struct Submenu
    {
        std::string label;
        std::function<void()> enter;
        std::function<void()> up;
        std::function<void()> press;
        std::function<void()> down;
        /** The menu closes while the submenu is open (time-out or "Scherm verversen"): reset its state. */
        std::function<void()> close;
    };
    void SetSubmenu(const Submenu &submenu);

    /** The open submenu is done ("terug" at its top): show the main menu again. */
    void SubmenuDone();

    /** Close the menu (also from a submenu's own time-out): show the overview. */
    void Close();

    /** True while the menu (or one of its submenus) is open. */
    bool IsOpen();

    /**
     * Seconds since the last turn or press of the dial (INT_MAX when never since the start). On battery the CoreInk
     * stays on until a while after it, then closes the menu and switches off.
     */
    int SecondsSinceInput();

    /**
     * Open the menu as if the dial was used: after a wake by the wheel (deep sleep on USB) or a power-on by hand, which should show
     * the menu, not start a round.
     */
    void Open();

    /**
     * How long the module stays on after the last dial input before it switches off: 30 s, but 2 minutes in the
     * smartphones list (pairing a phone takes a while on the phone: Bluetooth settings, search, pair).
     */
    int IdleBeforePowerOff_s();
} // namespace DeviceMenu
