#include <control_panel.hpp>
#include <device_menu.hpp>
#include <mac_address.hpp>

#include <cstdlib>
#include <vector>
#include <set>
#include <string>

#include <esp_log.h>
#include <esp_bt.h>
#include <esp_bt_main.h>
#include <esp_gatt_common_api.h>
#include <esp_gap_bt_api.h>

#include <freertos/FreeRTOS.h>
#include <freertos/event_groups.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <presence_detection.hpp>
#include <scheduler.hpp>
#include <measurements.hpp>
#include <secure_upload.hpp>
#include <util/error.hpp>
#include <util/delay.hpp>
#include <util/format.hpp>
#include <util/nvs.hpp>
#include <util/strings.hpp>
#include <util/buttons.hpp>
#include <util/screen.hpp>
#include <util/timer.hpp>
#include <generic_esp_32.hpp>
#include <driver/gpio.h>

#define LEFT_INPUT_PIN 37
#define PRESS_INPUT_PIN 38
#define RIGHT_INPUT_PIN 39

constexpr const char *NVS_NAMESPACE = "twomes_storage";
constexpr const char *TAG = "MAC Address";

constexpr const uint64_t EXIT_TIMEOUT_S = Timer::Timeout::MINUTE * 2;
constexpr const char *ONBOARDING_PAIR_NAME = "NeedForHeat_OK"; // change also in presence_detection.cpp

namespace ControlPanel
{
    constexpr const EventBits_t EVENT_BUTTON_UP = 1 << 0;
    constexpr const EventBits_t EVENT_BUTTON_PRESS = 1 << 1;
    constexpr const EventBits_t EVENT_BUTTON_DOWN = 1 << 2;
    constexpr const EventBits_t EVENT_BACK = 1 << 3;
    constexpr const EventBits_t EVENT_ALL_EVENTS = EVENT_BUTTON_UP | EVENT_BUTTON_PRESS | EVENT_BUTTON_DOWN | EVENT_BACK;

    static EventGroupHandle_t s_events = xEventGroupCreate();

    // Screen::Instance() on use, not in a global: see generic_esp_32.cpp (no screen init before the scheduler runs).
    Menu menuState;

    static PresenceDetection::UseBluetooth *useBluetoothPtr = nullptr;

    void ReadOnboardedSmartphones(std::vector<std::string> smartphoneList, uint8_t position)
    {		
        // Create a list of text to display
        std::vector<std::string> onboardedLines = {
            "SMARTPHONES:", 
            "+ toevoegen"
        };

        // Add smartphones with prefix "- " to the onboardedLines vector
        for (const std::string& smartphoneName : smartphoneList) {
            // onboardedLines.push_back("- " + smartphoneName);
            onboardedLines.push_back(smartphoneName);
        }

        // Add "terug" to the end of the OnboardedLines vector
        onboardedLines.push_back("terug");
        Screen::Instance().DrawMenu(onboardedLines, position);
    }

    void CreateOnboardedSmartphone()
    {
        // Create a list of text to display
        std::vector<std::string> createOnboardedSmartphoneScreenLines = {
            "TOEVOEGEN?", 
            "Ga op je mobiel",
            "naar Bluetooth",
            "en koppel met:",
        };

        // Add Bluetooth device name to the end of the OnboardedLines vector
        createOnboardedSmartphoneScreenLines.push_back(ONBOARDING_PAIR_NAME);

        // Add "terug" to the end of the OnboardedLines vector

        createOnboardedSmartphoneScreenLines.push_back("terug");
        Screen::Instance().DrawMenu(createOnboardedSmartphoneScreenLines, 5);
    }


    void DeleteOnboardedSmartphone(std::vector<std::string> smartphoneList, uint8_t highlightedLine, uint8_t phoneID)
    {		
        std::vector<std::string> infoScreenLines = {
            smartphoneList[phoneID].c_str(),
            "VERWIJDEREN?", 
            "Ja",
            "Nee",
            "terug"
        };
        Screen::Instance().DrawMenu(infoScreenLines, highlightedLine);
    }


    /** Leave the smartphones list: release Bluetooth (doing this after the e-ink update seems more stable). */
    void ResetState()
    {
        menuState = Menu::idle;
        if (useBluetoothPtr != nullptr)
        {
            delete useBluetoothPtr;
            useBluetoothPtr = nullptr;
        }
    }

    /** Time-out (2 min without the dial): back to the overview. */
    void ExitControlPanel()
    {
#ifdef M5STACK_COREINK
        // Part of the device menu: the menu closes (and calls ResetState through Submenu::close).
        ResetState();
        DeviceMenu::Close();
#else
        Screen::Instance().DisplayInfoQR();
        ResetState();
#endif
    }

    /** "terug" at the top of the smartphones list: back to the device menu. */
    void LeaveToDeviceMenu()
    {
        ResetState();
#ifdef M5STACK_COREINK
        DeviceMenu::SubmenuDone();
#else
        Screen::Instance().DisplayInfoQR();
#endif
    }

    void ExitOnboardingScreen()
    {
        xEventGroupSetBits(s_events, EVENT_BACK);
    }

    static Timer::Timer s_timer("ExitControlPanel", ExitControlPanel, EXIT_TIMEOUT_S);

    void MenuTask(void *pvParams)
    {
        while (true)
        {
            auto events = xEventGroupWaitBits(s_events, EVENT_ALL_EVENTS, pdTRUE, pdFALSE, portMAX_DELAY);

            switch (events)
            {
            case EVENT_BUTTON_UP:
                OnboardingMenuState(ButtonActions::up);
                break;
            case EVENT_BUTTON_PRESS:
                OnboardingMenuState(ButtonActions::press);
                break;
            case EVENT_BUTTON_DOWN:
                OnboardingMenuState(ButtonActions::down);
                break;
            case EVENT_BACK:
                // imitate a button press that pressed return.
                if (menuState == Menu::create_onboarded)
                {
                    OnboardingMenuState(ButtonActions::press);
                }
                break;
            }
        }
    }

    void OnboardingMenuState(ButtonActions button)
    {
        static uint8_t highlightedLine = 1, smartphoneIndex;

        // Reset timer, since this function ran because of a button press.
        s_timer.StartOrReset();

        switch (menuState)
        {
            case Menu::idle:
                // go out of idle the moment of interaction 
                if (button == ButtonActions::up || button == ButtonActions::down || button == ButtonActions::press) 
                {
                    menuState = Menu::read_onboarded;
                    highlightedLine = 1;
                    ReadOnboardedSmartphones(getSmartphones(), highlightedLine);
                }
                break;
            case Menu::read_onboarded:
                if (button == ButtonActions::up)
                {
                    if (highlightedLine) //TODO: why this guard?
                    {
                        highlightedLine--;
                        //jump to last menu item if highlightedLine <= 1
                        if (highlightedLine < 1) {
                            highlightedLine = getSmartphones().size() + 2;
                        }
                        ReadOnboardedSmartphones(getSmartphones(), highlightedLine);
                    }
                }
                else if (button == ButtonActions::down)
                {
                    highlightedLine++;
                    //jump to first menu item if highlightedLine >= last menu item
                    if (highlightedLine > (getSmartphones().size() + 2)) {
                        highlightedLine = 1;
                    }
                    ReadOnboardedSmartphones(getSmartphones(), highlightedLine);
                }
                if (button == ButtonActions::press && highlightedLine == 1)
                {   
                    CreateOnboardedSmartphone();
                    // Make device discoverable as Bluetooth Classic-only device with A2DP profile
                    PresenceDetection::InitializeOptions options{};
                    options.EnableA2DPSink = true;
                    options.EnableDiscoverable = true;

                    useBluetoothPtr = new PresenceDetection::UseBluetooth(options);

                    menuState = Menu::create_onboarded;
                    break;
                }
                else if (button == ButtonActions::press)
                {
                    if (highlightedLine == (getSmartphones().size() + 2)) {
                        s_timer.Stop();
                        LeaveToDeviceMenu();
                    } else {
                        menuState = Menu::delete_onboarded;
                        smartphoneIndex = highlightedLine - 2;// phone
                        highlightedLine = 3; 
                        DeleteOnboardedSmartphone(getSmartphones(), highlightedLine, smartphoneIndex);
                    }
                    break;
                }
                break;
            case Menu::create_onboarded:
                if(button == ButtonActions::press)
                {
                    menuState = Menu::read_onboarded;
                    highlightedLine = 1;
                    ReadOnboardedSmartphones(getSmartphones(), highlightedLine);

                    // Release bluetooth (doing this after e-ink screen update seems more stable)
                    if (useBluetoothPtr != nullptr)
                    {
                        delete useBluetoothPtr;
                        useBluetoothPtr = nullptr;
                    }
                }
                // Only "terug" is on this screen: up/down change nothing (they fell through into the delete menu,
                // with a phone index from an earlier visit).
                break;
            case Menu::delete_onboarded:
                if (button == ButtonActions::up)
                {
                    if(highlightedLine) //TODO: why this guard?
                    {
                        highlightedLine--;
                        //jump to last menu item if highlightedLine <= 1
                        if (highlightedLine <= 1) {
                            highlightedLine = 4;
                        }
                        DeleteOnboardedSmartphone(getSmartphones(), highlightedLine, smartphoneIndex);
                        break;
                    }
                }
                else if (button == ButtonActions::down)
                {
                    highlightedLine++;
                    //jump to first menu item if highlightedLine >= last menu item
                    if (highlightedLine > 4) {
                        highlightedLine = 2;
                    }
                    DeleteOnboardedSmartphone(getSmartphones(), highlightedLine, smartphoneIndex);
                    break;
                }
                if((button == ButtonActions::press && highlightedLine == 3) || highlightedLine == 4)
                {   
                    menuState = Menu::read_onboarded;
                    highlightedLine = 1;
                    ReadOnboardedSmartphones(getSmartphones(), highlightedLine);
                    break;
                }
                else if(button == ButtonActions::press && highlightedLine == 2)
                {
                    MACAddres::deleteOnboardedSmartphoneFromNVS(smartphoneIndex);
                    menuState = Menu::read_onboarded;
                    highlightedLine = 1;
                    ReadOnboardedSmartphones(getSmartphones(), highlightedLine);
                    break;
                }
        }
    }

    std::vector<std::string> getSmartphones()
    {   
        bool empty = false;
        char delimiter = ';'; 
        std::string smartphones;
        auto err = NVS::Get(NVS_NAMESPACE, NVS_ONBOARDED_BT_NAMES_KEY, smartphones);
    	std::vector<std::string> smartphoneList = Strings::Split(smartphones, delimiter);

        return smartphoneList;
    }

    void up()
    {
        xEventGroupSetBits(s_events, EVENT_BUTTON_UP);
    }

    void press()
    {
        xEventGroupSetBits(s_events, EVENT_BUTTON_PRESS);
    }

    void down()
    {
        xEventGroupSetBits(s_events, EVENT_BUTTON_DOWN);
    }

    void initialzeButtons()
    {
#ifdef M5STACK_COREINK
        // The device menu owns the dial (GPIO 37, 38, 39) and forwards it while "Smartphones" is open.
        DeviceMenu::SetSubmenu({"Smartphones",
                                []
                                {
                                    if (menuState == Menu::idle)
                                        press(); // idle + any button opens the list
                                },
                                up, press, down,
                                []
                                {
                                    s_timer.Stop();
                                    ResetState();
                                }});
#else
        // Configure GPIO for calibration button.
        gpio_config_t leftButton = {};
        leftButton.intr_type = GPIO_INTR_NEGEDGE;
        leftButton.mode = GPIO_MODE_INPUT;
        leftButton.pin_bit_mask = (1ULL << GPIO_NUM_37);
        leftButton.pull_down_en = GPIO_PULLDOWN_DISABLE;
        leftButton.pull_up_en = GPIO_PULLUP_DISABLE; // GPIO 34-39 are input-only (no internal pull-up); the CoreInk has external ones
        auto err = gpio_config(&leftButton);
        Error::CheckAppendName(err, "ControlPanel", "An error occured when configuring GPIO for rocker button 'up'");

        gpio_config_t pressButton = {};
        pressButton.intr_type = GPIO_INTR_NEGEDGE;
        pressButton.mode = GPIO_MODE_INPUT;
        pressButton.pin_bit_mask = (1ULL << GPIO_NUM_38);
        pressButton.pull_down_en = GPIO_PULLDOWN_DISABLE;
        pressButton.pull_up_en = GPIO_PULLUP_DISABLE; // GPIO 34-39 are input-only (no internal pull-up); the CoreInk has external ones
        err = gpio_config(&pressButton);
        Error::CheckAppendName(err, "ControlPanel", "An error occured when configuring GPIO for rocker button 'press'");

        gpio_config_t rightButton = {};
        rightButton.intr_type = GPIO_INTR_NEGEDGE;
        rightButton.mode = GPIO_MODE_INPUT;
        rightButton.pin_bit_mask = (1ULL << GPIO_NUM_39);
        rightButton.pull_down_en = GPIO_PULLDOWN_DISABLE;
        rightButton.pull_up_en = GPIO_PULLUP_DISABLE; // GPIO 34-39 are input-only (no internal pull-up); the CoreInk has external ones
        err = gpio_config(&rightButton);
        Error::CheckAppendName(err, "ControlPanel", "An error occured when configuring GPIO for rocker button 'down'");

        Buttons::ButtonPressHandler::AddButton(GPIO_NUM_38, "Press", 0, press, nullptr);
        Buttons::ButtonPressHandler::AddButton(GPIO_NUM_39, "Down", 0, down, nullptr);
        Buttons::ButtonPressHandler::AddButton(GPIO_NUM_37, "Up", 0, up, nullptr);
#endif // M5STACK_COREINK

        auto success = xTaskCreatePinnedToCore(MenuTask,
                                               "MenuTask",
                                               4096,
                                               nullptr,
                                               1,
                                               nullptr,
                                               APP_CPU_NUM);
        if (success != pdPASS)
            ESP_LOGE(TAG, "An error occurred when starting task MenuTask");

        menuState = Menu::idle;
    }

}
