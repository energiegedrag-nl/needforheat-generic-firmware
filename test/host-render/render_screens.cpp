// Host renderer for the e-ink screens: draws every screen of include/util/screen_layout.hpp with sample data,
// once per font set, and writes them as 1-bit PBM images (200x200), to check the layout before flashing.
// Built and run in CI (.github/workflows/build.yml, job screen-renders) against LovyanGFX on Linux; see README.md.
#include <util/phone_list.hpp>
#include <util/screen_layout.hpp>

#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace
{
	using Step = ScreenLayout::Step;
	using S = ScreenLayout::StepState;

	struct Sample
	{
		const char *name;
		std::function<void(ScreenLayout &)> draw;
	};

	std::vector<Step> ProvisioningSteps(int stage)
	{
		return {
			{S::Done, "Bluetooth: OK"},
			{S::Done, "Server: TEST"},
			{stage == 0 ? S::Active : stage == 1 ? S::Failed : S::Done, "Wifi: Thuisnetwerk-5G"},
			{stage == 2 ? S::Active : S::Todo, "Eerste meting"},
		};
	}

	ScreenLayout::Status Big(const char *label, const char *value, const char *unit)
	{
		ScreenLayout::Status s;
		s.date = "18 nov";
		s.badge = "TEST";
		s.device = "";
		s.bigLabel = label;
		s.bigValue = value;
		s.bigUnit = unit;
		s.tiles = {{"icon:gas", "1,2 m³"}, {"DSMR", "5.0"}, {"lezer", "aan"}};
		s.footerLeft = "icon:uploaded 14:10";
		s.footerRight = "icon:info";
		return s;
	}

	ScreenLayout::Status P1Base(const char *label, const char *value, const char *unit,
								std::vector<std::pair<std::string, std::string>> tiles, const char *supply)
	{
		ScreenLayout::Status s = Big(label, value, unit);
		s.tiles = std::move(tiles);
		s.footerRight = supply;
		return s;
	}

	const std::vector<Sample> &Samples()
	{
		static const std::vector<Sample> samples = {
			{"01-provisioning-qr", [](ScreenLayout &l)
			 { l.DrawProvisioningQR("NFH:EENCWPCNLYASGRLHRGV4333G", "NFH_3C4D5E", "Woonkamer", "v1.2.0-rc.6"); }},
			{"01b-provisioning-qr-release", [](ScreenLayout &l)
			 { l.DrawProvisioningQR("NFH:EENCWPCNLYASGRLHRGV4333G", "NFH_3C4D5E", "Woonkamer", "v1.2.0"); }},
			{"01d-provisioning-qr-off", [](ScreenLayout &l)
			 { l.DrawSwitchedOffQR("HTTPS://ENERGIEGEDRAG.NL/NFH/776B", "Woonkamer", "v1.2.0"); }},
			{"01e-provisioning-qr-off-p1", [](ScreenLayout &l)
			 { l.DrawSwitchedOffQR("HTTPS://ENERGIEGEDRAG.NL/NFH/4F45", "P1-lezer", "v2.0.0-rc.7"); }},
			{"01c-provisioning-qr-p1", [](ScreenLayout &l)
			 { l.DrawProvisioningQR("NFH:EENCWPCNLYASGRLHRGV4333G", "NFH_3C4D5E", "P1-lezer", "v1.1.0-rc.2"); }},
			{"02a-steps-app-connected", [](ScreenLayout &l)
			 {
				 std::vector<Step> steps = {{S::Done, "Bluetooth: OK"}, {S::Todo, "Server: TEST"}, {S::Todo, "Wifi"}, {S::Todo, "Eerste meting"}};
				 l.DrawSteps("Koppelen", "2 van 4", steps, "Kies in de app je wifi-netwerk.", "Houd de app open");
			 }},
			{"04b-paired-no-overview-yet", [](ScreenLayout &l)
			 { l.DrawMessage("Woonkamer", {"Gekoppeld.", "De eerste meting verschijnt hier binnen enkele minuten."}, ""); }},
			{"02-steps-wifi", [](ScreenLayout &l)
			 { l.DrawSteps("Koppelen", "3 van 4", ProvisioningSteps(0), "Verbinden met wifi (tot 30 s)...",
						   "Houd de app open"); }},
			{"03-steps-wifi-failed", [](ScreenLayout &l)
			 { l.DrawSteps("Koppelen", "3 van 4", ProvisioningSteps(1),
						   "Klopt het wachtwoord? Is het 2,4 GHz? De module begint opnieuw.", ""); }},
			{"04-steps-activating", [](ScreenLayout &l)
			 { l.DrawSteps("Koppelen", "4 van 4", ProvisioningSteps(2), "Aanmelden en eerste meting versturen...",
						   "Houd de app open"); }},
			{"05-activation-failed", [](ScreenLayout &l)
			 { l.DrawMessage("Activeren lukt niet",
							 {"Server geeft een fout. Staat de module in de app?",
							  "Opnieuw koppelen? Druk op aan en houd dan de knop bovenop 10 s vast."},
							  "Over 30 min (500)"); }},
			{"06-info-qr", [](ScreenLayout &l)
			 { l.DrawQR("https://www.needforheat.nl/info/living-room-module", 10, "  Info? Scan!  "); }},
			{"07-status-living-room", [](ScreenLayout &l)
			 {
				 ScreenLayout::Status s;
				 s.date = "18 nov";
				 s.badge = "TEST";
				 s.device = "Slaapkamer 2";
				 s.battery = 5; // on USB power
				 s.bigLabel = "CO₂";
				 s.bigValue = "612";
				 s.bigUnit = "ppm";
				 s.tiles = {{"icon:temperature", "20,5°C"}, {"icon:humidity", "48%"}, {"icon:person", "2"}};
				 s.footerLeft = "icon:uploaded 14:10";
				 s.footerRight = "icon:info";
				 l.DrawStatus(s);
			 }},
			{"08-status-p1", [](ScreenLayout &l)
			 {
				 ScreenLayout::Status s;
				 s.date = "18 nov"; // with a TEST badge the weekday is left out
				 s.badge = "TEST";
				 s.device = "P1";
				 s.battery = 4;
				 s.bigLabel = "icon:power";
				 s.bigValue = "0,42";
				 s.bigUnit = "kW";
				 s.tiles = {{"icon:gas", "1,2 m³"}, {"DSMR", "5.0"}, {"lezer", "aan"}};
				 s.footerLeft = "icon:uploaded di"; // last upload earlier this week
				 s.footerRight = "icon:info";
				 l.DrawStatus(s);
			 }},
			{"09-status-offline", [](ScreenLayout &l)
			 {
				 ScreenLayout::Status s;
				 s.date = "do 19 nov";
				 s.wifiConnected = false;
				 s.device = "P1";
				 s.battery = 3;
				 s.bigLabel = "icon:power";
				 s.bigValue = "-1,85";
				 s.bigUnit = "kW";
				 s.tiles = {{"icon:gas", "0,0 m³"}, {"DSMR", "5.0"}};
				 s.footerLeft = "icon:not_uploaded 128 metingen"; // DisplayStatus clears footerRight then
				 s.footerRight = "";
				 l.DrawStatus(s);
			 }},
			{"10-menu", [](ScreenLayout &l)
			 {
				 l.DrawMenu({"SMARTPHONES:", "+ toevoegen", "Telefoon van Sam", "Pixel 8", "iPhone 15 Pro Max van iemand",
							 "Galaxy A54", "Fairphone 5", "terug"},
							6);
			 }},
			// Registering a smartphone: the longest Bluetooth names (PhoneList::PairingName); see PairingNamesFit().
			{"10b-pairing-name-kids-room", [](ScreenLayout &l)
			 { l.DrawMenu({"TOEVOEGEN?", "Ga op je mobiel", "naar Bluetooth", "en koppel met:",
						   PhoneList::PairingName("Kinderkamer 2"), "terug"}, 5); }},
			{"10c-pairing-name-other", [](ScreenLayout &l)
			 { l.DrawMenu({"TOEVOEGEN?", "Ga op je mobiel", "naar Bluetooth", "en koppel met:",
						   PhoneList::PairingName("Andere ruimte 2"), "terug"}, 5); }},
			// Subscript digits in a menu row, highlighted or not, and in a message.
			{"10d-menu-subscript", [](ScreenLayout &l)
			 { l.DrawMenu({"Status", "CO₂-sensor: geen", "CO₂ kalibreren", "terug"}, 2); }},
			{"10e-message-subscript", [](ScreenLayout &l)
			 { l.DrawMessage("CO₂ kalibreren", {"Geen CO₂-sensor gevonden.", "Er is niets aangepast."}, ""); }},
			// The device menu (DeviceMenu, 21-11): main menu, the Status and Batterij pages, a confirmation.
			{"30-device-menu", [](ScreenLayout &l)
			 {
				 l.DrawMenu({"Menu", "Smartphones", "Status", "Batterij", "Batterijpiep", "Nu meten", "Scherm verversen",
							 "Info", "Wifi opnieuw", "Uitzetten", "Herstarten", "terug"},
							1);
			 }},
			{"31-device-menu-bottom", [](ScreenLayout &l)
			 {
				 l.DrawMenu({"Menu", "Smartphones", "Status", "Batterij", "Batterijpiep", "Nu meten", "Scherm verversen",
							 "Info", "Wifi opnieuw", "Uitzetten", "Herstarten", "terug"},
							10);
			 }},
			{"32-menu-status", [](ScreenLayout &l)
			 {
				 l.DrawMenu({"Status", "FE2E-979798", "Firmware 1.2.0r16", "Server: productie", "Wifi: terhofte",
							 "Signaal: -61 dBm", "Verstuurd: 14:32", "Laatste code: 200", "Onverzonden: 0",
							 "Kalibratie: +22 ppm", "terug"},
							0);
			 }},
			{"33-menu-battery", [](ScreenLayout &l)
			 {
				 l.DrawMenu({"Batterij", "Spanning: 3,95 V", "Lading: 78%", "Voeding: nee", "Nog: ±18 u",
							 "terug"},
							0);
			 }},
			{"36-menu-status-detail", [](ScreenLayout &l)
			 { l.DrawMessage("Status", {"Wifi: Fritz!Box 7590 VR gastnetwerk"}, "indrukken: terug"); }},
			{"34-menu-confirm-wifi", [](ScreenLayout &l)
			 { l.DrawMenu({"Wifi opnieuw?", "Nee", "Ja, wifi vergeten"}, 1); }},
			{"37-menu-confirm-off", [](ScreenLayout &l)
			 { l.DrawMenu({"Uitzetten?", "Nee", "Ja, uitzetten"}, 2); }},
			{"38-menu-switching-off", [](ScreenLayout &l)
			 {
				 l.DrawMessage("Uitzetten",
							   {"De module meet en verstuurt niets meer, ook niet aan de USB-kabel.",
								"Weer aan: druk kort op de aan/uit-knop."},
							   "");
			 }},
			{"35-status-three-tiles-wide", [](ScreenLayout &l)
			 {
				 ScreenLayout::Status s;
				 s.date = "za 21 nov";
				 s.device = "Woonkamer";
				 s.battery = 5;
				 s.bigLabel = "CO₂";
				 s.bigValue = "612";
				 s.bigUnit = "ppm";
				 s.tiles = {{"icon:temperature", "-10,5°C"}, {"icon:humidity", "100%"}, {"icon:person", "12"}};
				 s.footerLeft = "icon:uploaded 14:10";
				 l.DrawStatus(s);
			 }},
			// The widest values that occur at home: they must fit with their unit.
			{"11-status-co2-high", [](ScreenLayout &l)
			 { l.DrawStatus(Big("CO₂", "1850", "ppm")); }},
			{"12-status-power-export", [](ScreenLayout &l)
			 { l.DrawStatus(Big("stroom", "-12,4", "kW")); }},
			{"13-status-power-high", [](ScreenLayout &l)
			 { l.DrawStatus(Big("stroom", "17,3", "kW")); }},
			{"14-status-temperature", [](ScreenLayout &l)
			 { l.DrawStatus(Big("binnen", "21,5", "°C")); }},
			{"15-status-gas-rate", [](ScreenLayout &l)
			 { l.DrawStatus(Big("gas", "1,25", "m³/h")); }},
			// P1-BASE v3 with the P1 reader firmware (needforheat-p1-reader-firmware, src/p1.cpp): screen 8 (P1 overview)
			// and screen 9 (P1 cable diagnosis), with the texts that firmware uses; supply indicator in the footer.
			{"16-p1base-overview", [](ScreenLayout &l)
			 { l.DrawStatus(P1Base("icon:power", "0,42", "kW", {{"DSMR", "5.0"}, {"lezer", "aan"}, {"icon:charging", "120mA"}}, "P1")); }},
			{"17-p1base-dsmr3-usb", [](ScreenLayout &l)
			 { l.DrawStatus(P1Base("icon:power", "-1,85", "kW", {{"DSMR", "3.0"}, {"lezer", "uit"}, {"icon:charging", "uit"}}, "USB")); }},
			{"18-p1base-no-data", [](ScreenLayout &l)
			 { l.DrawStatus(P1Base("slimme meter", "stuurt niets", "", {{"controleer de kabel", ""}}, "accu")); }},
			{"19-p1base-dsmr2-on-battery", [](ScreenLayout &l)
			 { l.DrawStatus(P1Base("stroom", "0,42", "kW", {{"DSMR", "2.2"}, {"lezer", "aan"}, {"laden", "USB!"}}, "accu")); }},
			{"20-p1base-no-meter", [](ScreenLayout &l)
			 { l.DrawStatus(P1Base("slimme meter", "niet gevonden", "", {{"controleer de kabel", ""}}, "accu")); }},
			{"20b-p1base-bad-contact", [](ScreenLayout &l)
			 { l.DrawStatus(P1Base("slimme meter", "slecht contact", "", {{"steek de kabel opnieuw in", ""}}, "accu")); }},
			{"21-p1base-overloaded", [](ScreenLayout &l)
			 { l.DrawStatus(P1Base("P1 overbelast", "4,5", "V", {{"lezer", "aan"}, {"laden", "60mA"}}, "P1")); }},
			{"22-battery-day", [](ScreenLayout &l)
			 {
				 ScreenLayout::Status s;
				 s.date = "wo 18 nov";
				 s.device = "WK";
				 s.battery = 1;
				 s.bigLabel = "CO₂";
				 s.bigValue = "612";
				 s.bigUnit = "ppm";
				 s.tiles = {{"icon:temperature", "20,5°C"}, {"icon:humidity", "48%"}};
				 s.footerLeft = "opladen: ±18 u"; // BatteryMonitor::FooterText, Level::Day
				 l.DrawStatus(s);
			 }},
			{"23-battery-today", [](ScreenLayout &l)
			 {
				 ScreenLayout::Status s;
				 s.date = "wo 18 nov";
				 s.device = "WK";
				 s.battery = 0;
				 s.bigLabel = "CO₂";
				 s.bigValue = "612";
				 s.bigUnit = "ppm";
				 s.tiles = {{"icon:temperature", "20,5°C"}, {"icon:humidity", "48%"}};
				 s.footerLeft = "laad nu op: ±5 u"; // Level::Today
				 l.DrawStatus(s);
			 }},
			{"24-battery-critical", [](ScreenLayout &l)
			 { l.DrawMessage("Batterij bijna leeg", {"Sluit de USB-voeding aan.", "Het apparaat meet daarna gewoon verder."},
							 "lading 4%"); }},
			{"26-co2-calibration", [](ScreenLayout &l)
			 { l.DrawMessage("CO₂ kalibreren", {"Ligt de module buiten, in de open lucht?", "Draai het wieltje omlaag om te bevestigen."}, "30 s"); }},
			{"25-battery-empty", [](ScreenLayout &l)
			 { l.DrawMessage("Batterij leeg",
							 {"Het apparaat stopt met meten.", "Sluit de USB-voeding aan; daarna meet het vanzelf verder."},
							 ""); }},
			{"25b-battery-empty-off", [](ScreenLayout &l)
			 { l.DrawMessage("Batterij leeg",
							 {"De module is uit.", "Sluit de USB-voeding aan; daarna meet de module weer."},
							 ""); }},
			{"25c-battery-empty-off-bbase", [](ScreenLayout &l)
			 { l.DrawMessage("Batterij leeg",
							 {"De module is uit.",
							  "Plaats nieuwe AAA-batterijen en druk op de aan-uitknop, of sluit USB aan."},
							 ""); }},
			// Upload every few hours on battery (TODO #batch, design B): date and time of the measurement in the
			// header, upload status in the footer.
			{"27-batch-waiting", [](ScreenLayout &l)
			 {
				 ScreenLayout::Status s;
				 s.date = "icon:measured do 23:40"; // ruler: the time of the measurement
				 s.battery = 4;
				 s.bigLabel = "CO₂";
				 s.bigValue = "612";
				 s.bigUnit = "ppm";
				 s.tiles = {{"icon:temperature", "20,5°C"}, {"icon:humidity", "48%"}};
				 s.footerLeft = "icon:uploaded 22:00"; // measurements wait as planned
				 l.DrawStatus(s);
			 }},
			{"28-batch-all-sent-test", [](ScreenLayout &l)
			 {
				 ScreenLayout::Status s;
				 s.date = "icon:measured do 23:40"; // fits next to the badge
				 s.badge = "T";
				 s.battery = 3;
				 s.bigLabel = "CO₂";
				 s.bigValue = "1850";
				 s.bigUnit = "ppm";
				 s.tiles = {{"icon:temperature", "20,5°C"}, {"icon:humidity", "48%"}};
				 s.footerLeft = "icon:uploaded verstuurd"; // nothing waits
				 l.DrawStatus(s);
			 }},
			{"29-batch-late", [](ScreenLayout &l)
			 {
				 ScreenLayout::Status s;
				 s.date = "icon:measured vr 01:30";
				 s.wifiConnected = false;
				 s.battery = 2;
				 s.bigLabel = "CO₂";
				 s.bigValue = "540";
				 s.bigUnit = "ppm";
				 s.tiles = {{"icon:temperature", "19,0°C"}, {"icon:humidity", "51%"}};
				 s.footerLeft = "icon:not_uploaded 128 metingen"; // no upload for longer than 3 h + 10 min
				 l.DrawStatus(s);
			 }},
			{"30-batch-p1-supply", [](ScreenLayout &l)
			 {
				 // The upload status has priority over the power source on the right.
				 ScreenLayout::Status s = P1Base("icon:power", "0,42", "kW", {{"DSMR", "5.0"}, {"lezer", "aan"}, {"icon:charging", "uit"}}, "accu");
				 s.date = "icon:measured do 23:40";
				 s.badge = "T";
				 s.footerLeft = "icon:uploaded 22:00";
				 l.DrawStatus(s);
			 }},
			{"31-batch-sent-yesterday", [](ScreenLayout &l)
			 {
				 // Upload intervals up to 24 h: the weekday when the last upload was not today.
				 ScreenLayout::Status s;
				 s.date = "icon:measured 9 dec 08:10"; // older than 6 days: the date
				 s.battery = 3;
				 s.bigLabel = "CO₂";
				 s.bigValue = "1240";
				 s.bigUnit = "ppm";
				 s.tiles = {{"icon:temperature", "21,5°C"}, {"icon:humidity", "45%"}};
				 s.footerLeft = "icon:uploaded di 23:50";
				 s.footerRight = "accu"; // left out when it does not fit next to the upload status
				 l.DrawStatus(s);
			 }},
			{"40-bbase-charging", [](ScreenLayout &l)
			 {
				 // A BatteryBASE charges the LiPo from its AAA cells: a plus in the battery icon, not the USB bolt.
				 ScreenLayout::Status s;
				 s.date = "icon:measured za 02:20";
				 s.battery = 6;
				 s.bigLabel = "CO₂";
				 s.bigValue = "655";
				 s.bigUnit = "ppm";
				 s.tiles = {{"icon:temperature", "19,8°C"}, {"icon:humidity", "51%"}, {"icon:person", "2"}};
				 s.footerLeft = "icon:uploaded 00:00";
				 l.DrawStatus(s);
			 }},
			{"41-usb-power", [](ScreenLayout &l)
			 {
				 // The same overview on USB power, for comparison: the bolt.
				 ScreenLayout::Status s;
				 s.date = "icon:measured za 02:20";
				 s.battery = 5;
				 s.bigLabel = "CO₂";
				 s.bigValue = "655";
				 s.bigUnit = "ppm";
				 s.tiles = {{"icon:temperature", "19,8°C"}, {"icon:humidity", "51%"}, {"icon:person", "2"}};
				 s.footerLeft = "icon:uploaded 02:20";
				 l.DrawStatus(s);
			 }},
			{"42-aaa-empty", [](ScreenLayout &l)
			 {
				 // Today: the BatteryBASE has marked its AAA cells empty (cellsEmpty); the LiPo still lasts a day or more.
				 ScreenLayout::Status s;
				 s.date = "icon:measured za 02:20";
				 s.battery = 6;
				 s.bigLabel = "CO₂";
				 s.bigValue = "655";
				 s.bigUnit = "ppm";
				 s.tiles = {{"icon:temperature", "19,8°C"}, {"icon:humidity", "51%"}, {"icon:person", "2"}};
				 s.footerLeft = "icon:uploaded 02:20";
				 s.footerRight = "AAA leeg";
				 l.DrawStatus(s);
			 }},
		};
		return samples;
	}

	bool WritePbm(LGFX_Sprite &canvas, const std::string &path)
	{
		FILE *f = std::fopen(path.c_str(), "wb");
		if (f == nullptr)
			return false;
		const int w = canvas.width(), h = canvas.height();
		std::fprintf(f, "P4\n%d %d\n", w, h);
		std::vector<unsigned char> row((w + 7) / 8);
		for (int y = 0; y < h; y++)
		{
			std::fill(row.begin(), row.end(), 0);
			for (int x = 0; x < w; x++)
				if (canvas.readPixelValue(x, y) == ScreenLayout::BLACK) // PBM: 1 is black
					row[x / 8] |= 0x80 >> (x % 8);
			std::fwrite(row.data(), 1, row.size(), f);
		}
		std::fclose(f);
		return true;
	}
} // namespace

namespace
{
	/** The participant looks for this name on the phone, so it may never be cut off (all rooms of the server). */
	bool PairingNamesFit(LGFX_Sprite &canvas, const ScreenLayout::FontSet &fonts)
	{
		bool fit = true;
		canvas.setFont(fonts.text);
		for (const char *room : {"Woonkamer", "Keuken", "Slaapkamer", "Werkkamer", "Kinderkamer", "Eetkamer", "Badkamer", "Hal",
								 "Overloop", "Zolder", "Bijkeuken", "Garage", "Andere ruimte"})
			for (const char *number : {"", " 2", " 3", " 4", " 5", " 6", " 7", " 8", " 9"})
			{
				const std::string name = PhoneList::PairingName(std::string(room) + number);
				const int width = canvas.textWidth(name.c_str());
				if (width > ScreenLayout::W - 10) // the margins of DrawMenu
				{
					std::fprintf(stderr, "%s: \"%s\" is too wide (%d)\n", fonts.name, name.c_str(), width);
					fit = false;
				}
			}
		return fit;
	}
} // namespace

int main(int argc, char **argv)
{
	std::string outDir = argc > 1 ? argv[1] : ".";
	LGFX_Sprite canvas;
	canvas.setColorDepth(1);
	if (canvas.createSprite(ScreenLayout::W, ScreenLayout::H) == nullptr)
	{
		std::fprintf(stderr, "Cannot create the sprite.\n");
		return 1;
	}
	canvas.setPaletteColor(ScreenLayout::BLACK, 0x000000u);
	canvas.setPaletteColor(ScreenLayout::WHITE, 0xFFFFFFu);

	int failures = 0;
	const auto &sets = ScreenLayout::FontSets();
	for (size_t i = 0; i < sets.size(); i++)
	{
		if (i == 0 && !PairingNamesFit(canvas, sets[i])) // the first set is the one devices use
			failures++;
		for (const auto &sample : Samples())
		{
			ScreenLayout layout(canvas, sets[i]);
			sample.draw(layout);
			std::string path = outDir + "/" + sample.name + "-font" + std::to_string(i) + ".pbm";
			if (!WritePbm(canvas, path))
			{
				std::fprintf(stderr, "Cannot write %s\n", path.c_str());
				failures++;
			}
		}
		std::printf("font%zu: %s\n", i, sets[i].name);
	}
	return failures == 0 ? 0 : 1;
}
