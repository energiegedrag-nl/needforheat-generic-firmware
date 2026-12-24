// Host test of include/util/phone_list.hpp: how the devices of a household keep the same list of smartphones.
#include <util/phone_list.hpp>

#include <cstdio>

using namespace PhoneList;

namespace
{
	Entry Phone(uint8_t id, const char *name = "Phone", bool removed = false, uint32_t changedAt = 0)
	{
		Entry entry;
		entry.mac[5] = id;
		entry.name = name;
		entry.removed = removed;
		entry.changedAt = changedAt;
		return entry;
	}

	bool Same(const List &a, const List &b) { return Digest(a) == Digest(b); }
}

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

	// Two devices with a phone each: both end with two, in any order, and a repeated list changes nothing.
	List a, b;
	check(Change(a, Phone(1, "Anna"), 1000), "add");
	check(!Change(a, Phone(1, "Anna"), 1001), "add again");
	Change(b, Phone(2, "Bob"), 1005);
	List a2 = a, b2 = b;
	check(Merge(a, b) && Merge(b2, a2) && Same(a, b2), "merge in both directions");
	check(!Merge(a, b) && !Merge(a, b2) && Registered(a).size() == 2, "merge again");
	b = b2;

	// Removed on a while c slept: c does not bring it back, and hears of it through b.
	List c = a;
	check(Change(a, Phone(1, "", true), 2000) && Registered(a).size() == 1, "remove");
	Merge(b, a);
	Merge(b, c);
	check(Registered(b).size() == 1, "old list does not bring back a removed phone");
	Merge(c, b);
	check(Same(a, b) && Same(b, c), "news travels through another device");

	// Added again later, also when this clock runs behind.
	check(Change(c, Phone(1, "Anna"), 1500) && Registered(c).size() == 2, "add again after removal");
	Merge(a, c);
	check(Registered(a).size() == 2, "newer addition wins although the clock ran behind");
	check(!Change(a, Phone(9, "", true), 5000), "removing an unknown phone");

	// The same second on two devices: the same choice on both.
	List x{Phone(3, "X", false, 50)}, y{Phone(3, "X", true, 50)};
	List x2 = x;
	Merge(x, y);
	Merge(y, x2);
	check(Same(x, y), "tie");

	// NVS and messages.
	check(Same(Parse(Serialize(a)), a) && Serialize(Parse(Serialize(a))) == Serialize(a), "NVS text");
	check(Parse("rubbish\n\n0102030405 1 0 x\n").empty(), "unreadable NVS text");
	std::string packed;
	for (const auto &entry : a)
		packed += Pack(entry);
	List unpacked;
	auto bytes = reinterpret_cast<const uint8_t *>(packed.data());
	check(Unpack(bytes, packed.size(), a.size(), unpacked) && Same(unpacked, a), "message");
	for (size_t size = 0; size < packed.size(); size++)
		check(!Unpack(bytes, size, a.size(), unpacked) && unpacked.empty(), "message cut off");
	check(!Unpack(bytes, packed.size(), a.size() - 1, unpacked), "message with too much");

	// Names.
	const uint8_t mac[6] = {0, 0, 0, 0, 0xAB, 0x5C};
	check(CleanName("a;b\nc", mac) == "a,b c", "separators in a name");
	check(CleanName("", mac) == "Telefoon AB5C" && CleanName("  ", mac) == "Telefoon AB5C", "no name");
	check(CleanName(std::string(31, 'x') + "\xC3\xA9", mac) == std::string(31, 'x'), "whole characters only");

	// The older NVS keys: phones from before the list, and a change by older firmware.
	List old{Phone(1, "Anna"), Phone(2, "Bob")}, fresh;
	check(Reconcile(fresh, old) && Registered(fresh).size() == 2 && !Reconcile(fresh, old), "phones from before the list");
	List removedElsewhere{Phone(2, "Bob", true, 1700000000)};
	Merge(fresh, removedElsewhere);
	check(Registered(fresh).size() == 1, "a real change wins from a phone from before the list");
	List known{Phone(1, "Anna", false, 100), Phone(2, "Bob", false, 100)};
	check(Reconcile(known, {Phone(1, "Anna")}) && Registered(known).size() == 1, "removed by older firmware");

	// Never longer than the maximum; registered phones stay.
	List many;
	for (uint8_t i = 0; i < 60; i++)
	{
		Change(many, Phone(i, "p"), 100 + i);
		if (i >= 2)
			Change(many, Phone(i, "", true), 200 + i);
	}
	check(many.size() == MAX_ENTRIES && Registered(many).size() == 2, "length");

	// The meeting: 30 s into a round of 10 minutes; on battery in one of four upload rounds.
	const int64_t round = 1798113600; // 2026-12-24 12:00 UTC
	check(SecondsUntilMeeting(round + 7, 600, true) == 23 && SecondsUntilMeeting(round + 19, 600, true) == 11, "wait");
	check(SecondsUntilMeeting(round + 32, 600, true) == 0 && SecondsUntilMeeting(round + 36, 600, true) == -1, "late");
	check(SecondsUntilMeeting(round + 607, 600, true) == 23, "every round with power from outside");
	check(SecondsUntilMeeting(round + 7, 30, true) == -1 && SecondsUntilMeeting(0, 600, true) == -1, "no meeting");
	for (int64_t offset_h : {1, 2}) // uploads at local 0, 3, 6 ... h, in winter and in summer
	{
		int meetings = 0;
		for (int64_t h = 0; h < 24; h += 3)
			meetings += SecondsUntilMeeting(round + (h - offset_h) * 3600 + 7, 600, false) >= 0;
		check(meetings == 2, "twice a day on battery");
	}

	// The Bluetooth name.
	check(PairingName("") == "NeedForHeat_OK" && PairingName("Slaapkamer 2") == "NFH Slaapkamer 2", "pairing name");
	check(PairingName("Andere ruimte") == "NFH Andere" && PairingName("Andere ruimte 2") == "NFH Andere 2", "short name");

	std::printf("phone_list_test: %s\n", failures ? "FAILED" : "ok");
	return failures ? 1 : 0;
}
