#pragma once

/**
 * When the screen gets a full refresh (it flashes black and white a few times, and leaves no ghosts) and when a fast
 * one. Header-only and without ESP-IDF, so it is tested on the PC (test/host).
 */
namespace RefreshPolicy
{
	/** Fast refreshes in a row, at most, before a full one against ghosting. */
	constexpr int FAST_LIMIT = 10;

	/** Overviews in the first minutes of an hour get a full refresh: once an hour with a measurement every 10 minutes. */
	constexpr int FULL_REFRESH_MINUTES = 10;

	struct Situation
	{
		bool calmPanel = false;	 // EpdPanelD67: a fast refresh needs no inverted image and may follow any other image
		bool firstImage = false; // nothing drawn yet since the start: on battery every round is a start
		bool sameLayout = false; // the layout that is on the screen, with other values
		bool overview = false;	 // the overview with the measurements
		bool lasting = false;	 // stays while the module is off, for days perhaps: a full refresh fades the least
		int fastRefreshes = 0;	 // in a row, before this one
		int minuteOfHour = 0;
	};

	constexpr bool Fast(const Situation &s)
	{
		if (s.lasting)
			return false;
		if (s.firstImage)
			return s.calmPanel && s.overview && s.minuteOfHour >= FULL_REFRESH_MINUTES;
		return (s.sameLayout || s.calmPanel) && s.fastRefreshes < FAST_LIMIT;
	}
} // namespace RefreshPolicy
