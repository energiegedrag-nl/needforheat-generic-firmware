// Host test of include/util/epd_panel_id.hpp: which e-ink panel a CoreInk has.
#include <util/epd_panel_id.hpp>

#include <cstdio>

using EpdPanelId::Identify;
using EpdPanelId::Panel;

int main()
{
	int failures = 0;
	auto check = [&](bool ok, const char *what)
	{
		if (!ok)
		{
			std::printf("FAIL %s\n", what);
			failures++;
		}
	};
	check(Identify(0x00010001, 0x00000000) == Panel::GDEY0154D67, "new panel");
	check(Identify(0x00000000, 0x00F00000) == Panel::GDEW0154M09, "old panel, first lot");
	check(Identify(0x00000000, 0x00F01600) == Panel::GDEW0154M09, "old panel, second lot");
	check(Identify(0x00000000, 0x00000000) == Panel::Unknown, "data line low");
	check(Identify(0xFFFFFFFF, 0xFFFFFFFF) == Panel::Unknown, "data line high");
	check(Identify(0x00000001, 0x00E00100) == Panel::Unknown, "other values");
	std::printf("epd_panel_id_test: %s\n", failures ? "FAILED" : "ok");
	return failures ? 1 : 0;
}
