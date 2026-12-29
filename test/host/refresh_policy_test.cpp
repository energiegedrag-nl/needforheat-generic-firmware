// Host test of include/util/refresh_policy.hpp: full or fast refresh of the e-ink screen.
#include <util/refresh_policy.hpp>

#include <cstdio>

static int failures = 0;

static void Check(bool ok, const char *what)
{
	if (!ok)
	{
		std::printf("FAILED: %s\n", what);
		failures++;
	}
}

int main()
{
	using namespace RefreshPolicy;
	Situation s;
	s.firstImage = true;
	s.overview = true;
	s.minuteOfHour = 20;
	Check(!Fast(s), "old panel: the first image after a start is always a full refresh");
	s.calmPanel = true;
	Check(Fast(s), "new panel: an overview after a start is a fast one");
	s.minuteOfHour = 0;
	Check(!Fast(s), "new panel: a full one in the first round of the hour");
	s.minuteOfHour = 20;
	s.overview = false;
	Check(!Fast(s), "new panel: another first image (QR code, message) is a full one");

	s = {};
	Check(!Fast(s), "old panel: another layout is a full one");
	s.sameLayout = true;
	Check(Fast(s), "old panel: the same layout is a fast one");
	s.fastRefreshes = FAST_LIMIT;
	Check(!Fast(s), "old panel: a full one after the limit");
	s = {};
	s.calmPanel = true;
	Check(Fast(s), "new panel: another layout is a fast one too");
	s.fastRefreshes = FAST_LIMIT;
	Check(!Fast(s), "new panel: a full one after the limit");

	s = {};
	s.calmPanel = true;
	s.sameLayout = true;
	s.lasting = true;
	Check(!Fast(s), "an image that stays while the module is off is a full one");

	std::printf("refresh_policy_test: %s\n", failures ? "FAILED" : "ok");
	return failures ? 1 : 0;
}
