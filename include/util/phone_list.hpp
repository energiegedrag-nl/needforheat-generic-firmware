#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

/**
 * The list of registered smartphones as the devices of one household share it (PhoneSync). Header-only and without
 * ESP-IDF, so test/host/phone_list_test.cpp checks it on the PC.
 *
 * Every device keeps the whole list, with for each smartphone when it was added or removed. Merging keeps the newest
 * change per smartphone, whatever the order and however often a list arrives, so devices that sleep most of the time
 * and miss messages still end up with the same list. A removed smartphone stays in the list, marked: otherwise a device
 * that slept meanwhile would bring it back.
 */
namespace PhoneList
{
	constexpr size_t MAC_SIZE = 6;
	/** Bytes of a name that are kept; the screen shows about 18 characters. */
	constexpr size_t MAX_NAME = 32;
	/** More entries than this: the removed ones that changed longest ago go. */
	constexpr size_t MAX_ENTRIES = 32;

	struct Entry
	{
		uint8_t mac[MAC_SIZE] = {};
		uint32_t changedAt = 0; // Unix time of adding or removing
		bool removed = false;
		std::string name;
	};
	using List = std::vector<Entry>;

	inline int CompareMac(const Entry &a, const Entry &b)
	{
		for (size_t i = 0; i < MAC_SIZE; i++)
			if (a.mac[i] != b.mac[i])
				return a.mac[i] < b.mac[i] ? -1 : 1;
		return 0;
	}

	/** Without the characters that separate names in NVS, and at most MAX_NAME bytes (whole UTF-8 characters). */
	inline std::string CleanName(const std::string &name, const uint8_t *mac)
	{
		std::string clean;
		for (char c : name)
			clean += (static_cast<unsigned char>(c) < 0x20) ? ' ' : (c == ';' ? ',' : c);
		if (clean.size() > MAX_NAME)
		{
			size_t end = MAX_NAME;
			while (end > 0 && (static_cast<unsigned char>(clean[end]) & 0xC0) == 0x80)
				end--;
			clean.resize(end);
		}
		if (clean.find_first_not_of(' ') != std::string::npos)
			return clean;
		char fallback[20];
		std::snprintf(fallback, sizeof(fallback), "Telefoon %02X%02X", mac[4], mac[5]);
		return fallback;
	}

	/** Whether a is the newer change of the two; on the same second every device must make the same choice. */
	inline bool Wins(const Entry &a, const Entry &b)
	{
		if (a.changedAt != b.changedAt)
			return a.changedAt > b.changedAt;
		if (a.removed != b.removed)
			return a.removed;
		return a.name > b.name;
	}

	inline Entry *Find(List &list, const Entry &wanted)
	{
		for (auto &entry : list)
			if (CompareMac(entry, wanted) == 0)
				return &entry;
		return nullptr;
	}

	/** Forget the oldest removals when the list is too long. */
	inline void Prune(List &list)
	{
		while (list.size() > MAX_ENTRIES)
		{
			auto oldest = list.end();
			for (auto it = list.begin(); it != list.end(); ++it)
				if (it->removed && (oldest == list.end() || it->changedAt < oldest->changedAt ||
									(it->changedAt == oldest->changedAt && CompareMac(*it, *oldest) < 0)))
					oldest = it;
			if (oldest == list.end())
				return;
			list.erase(oldest);
		}
	}

	/** Take the newer changes of other into list; true when list changed. */
	inline bool Merge(List &list, const List &other)
	{
		bool changed = false;
		for (const auto &entry : other)
		{
			Entry *own = Find(list, entry);
			if (own == nullptr)
				list.push_back(entry);
			else if (Wins(entry, *own))
				*own = entry;
			else
				continue;
			changed = true;
		}
		if (changed)
			Prune(list);
		return changed;
	}

	/** Add (or remove) a smartphone here and now. A clock that runs behind does not undo it: always newer than before. */
	inline bool Change(List &list, Entry entry, uint32_t now)
	{
		entry.name = CleanName(entry.name, entry.mac);
		entry.changedAt = now > 0 ? now : 1;
		Entry *own = Find(list, entry);
		if (own == nullptr)
		{
			if (entry.removed)
				return false;
			list.push_back(entry);
			Prune(list);
			return true;
		}
		if (own->removed == entry.removed && (entry.removed || own->name == entry.name))
			return false;
		if (entry.removed)
			entry.name = own->name;
		if (entry.changedAt <= own->changedAt)
			entry.changedAt = own->changedAt + 1;
		*own = entry;
		return true;
	}

	/** The registered smartphones, in the order of the list. */
	inline List Registered(const List &list)
	{
		List registered;
		for (const auto &entry : list)
			if (!entry.removed)
				registered.push_back(entry);
		return registered;
	}

	/**
	 * Make list agree with the smartphones that are registered according to the older NVS keys: from before this list
	 * existed, written by a researcher, or changed by older firmware. Those changes get the oldest possible time.
	 */
	inline bool Reconcile(List &list, const List &registered)
	{
		bool changed = false;
		for (const auto &entry : registered)
		{
			Entry *own = Find(list, entry);
			if (own == nullptr || own->removed)
				changed |= Change(list, entry, 1);
		}
		List known = registered;
		for (auto &entry : list)
			if (!entry.removed && Find(known, entry) == nullptr)
			{
				entry.removed = true;
				entry.changedAt++;
				changed = true;
			}
		return changed;
	}

	/** One entry for a message: address, time, flags, length of the name, name. */
	inline std::string Pack(const Entry &entry)
	{
		std::string out(reinterpret_cast<const char *>(entry.mac), MAC_SIZE);
		for (int shift = 0; shift < 32; shift += 8)
			out += static_cast<char>((entry.changedAt >> shift) & 0xFF);
		out += static_cast<char>(entry.removed ? 1 : 0);
		const size_t length = std::min(entry.name.size(), MAX_NAME);
		out += static_cast<char>(length);
		return out + entry.name.substr(0, length);
	}

	/** Read count entries; false (and out empty) when the data does not fit exactly. */
	inline bool Unpack(const uint8_t *data, size_t size, size_t count, List &out)
	{
		out.clear();
		size_t at = 0;
		for (size_t i = 0; i < count; i++)
		{
			Entry entry;
			if (size - at < MAC_SIZE + 6)
				return out.clear(), false;
			std::copy(data + at, data + at + MAC_SIZE, entry.mac);
			at += MAC_SIZE;
			for (int shift = 0; shift < 32; shift += 8)
				entry.changedAt |= static_cast<uint32_t>(data[at++]) << shift;
			entry.removed = data[at++] & 1;
			const size_t length = data[at++];
			if (length > MAX_NAME || size - at < length)
				return out.clear(), false;
			entry.name = CleanName(std::string(reinterpret_cast<const char *>(data + at), length), entry.mac);
			at += length;
			out.push_back(entry);
		}
		if (at != size)
			return out.clear(), false;
		return true;
	}

	/** Same for two lists with the same contents, in any order (FNV-1a): devices compare this before sending a list. */
	inline uint64_t Digest(List list)
	{
		std::sort(list.begin(), list.end(), [](const Entry &a, const Entry &b) { return CompareMac(a, b) < 0; });
		uint64_t hash = 14695981039346656037ULL;
		for (const auto &entry : list)
			for (char c : Pack(entry))
				hash = (hash ^ static_cast<uint8_t>(c)) * 1099511628211ULL;
		return hash;
	}

	/** For NVS: a line per entry, "<address in hex> <time> <0 or 1> <name>". */
	inline std::string Serialize(const List &list)
	{
		std::string out;
		for (const auto &entry : list)
		{
			char head[32];
			std::snprintf(head, sizeof(head), "%02x%02x%02x%02x%02x%02x %lu %d ", entry.mac[0], entry.mac[1], entry.mac[2],
						  entry.mac[3], entry.mac[4], entry.mac[5], static_cast<unsigned long>(entry.changedAt),
						  entry.removed ? 1 : 0);
			out += head + entry.name + "\n";
		}
		return out;
	}

	/** Lines that cannot be read are left out. */
	inline List Parse(const std::string &text)
	{
		List list;
		for (size_t start = 0; start < text.size();)
		{
			size_t end = text.find('\n', start);
			if (end == std::string::npos)
				end = text.size();
			const std::string line = text.substr(start, end - start);
			start = end + 1;
			Entry entry;
			unsigned mac[MAC_SIZE];
			unsigned long changedAt = 0;
			int removed = 0, nameAt = 0;
			if (std::sscanf(line.c_str(), "%2x%2x%2x%2x%2x%2x %lu %d%n", &mac[0], &mac[1], &mac[2], &mac[3], &mac[4],
							&mac[5], &changedAt, &removed, &nameAt) != 8 ||
				static_cast<size_t>(nameAt) + 1 > line.size())
				continue;
			for (size_t i = 0; i < MAC_SIZE; i++)
				entry.mac[i] = static_cast<uint8_t>(mac[i]);
			entry.changedAt = static_cast<uint32_t>(changedAt);
			entry.removed = removed != 0;
			entry.name = CleanName(line.substr(nameAt + 1), entry.mac);
			if (Find(list, entry) == nullptr)
				list.push_back(entry);
		}
		return list;
	}

	/**
	 * Devices meet at a fixed time after the start of a measurement round, on the clock they all have: one with a CO2
	 * sensor finishes its upload some 12 s after one without (once 51 s, seen on 24-12-2026), so right after their own
	 * uploads they would keep missing each other. With power from outside in every round. On battery waiting costs energy, so only in one upload round
	 * per 12 hours: the uploads are 3 hours apart, so one of them falls in the first 3 of every 12 hours (UTC).
	 */
	constexpr int64_t MEET_AT_S = 60;
	constexpr int64_t MEET_FOR_S = 5;

	/** Seconds from now until the devices meet in this round; -1: not in this round, or it is too late. */
	inline int64_t SecondsUntilMeeting(int64_t now, int64_t roundInterval_s, bool onMains)
	{
		if (now <= 0 || roundInterval_s <= MEET_AT_S + MEET_FOR_S)
			return -1;
		const int64_t intoRound = now % roundInterval_s;
		if (intoRound >= MEET_AT_S + MEET_FOR_S - 1)
			return -1;
		if (!onMains && (now / (3 * 60 * 60)) % 4 != 0)
			return -1;
		return intoRound < MEET_AT_S ? MEET_AT_S - intoRound : 0;
	}

	/**
	 * The Bluetooth name of a device while a smartphone is being registered: "NFH Slaapkamer 2", as the participant
	 * named the room in the app. It has to fit on one line of the screen, so "Andere ruimte" is shortened.
	 */
	inline std::string PairingName(const std::string &room)
	{
		if (room.empty())
			return "NeedForHeat_OK";
		const std::string longName = "Andere ruimte";
		if (room.compare(0, longName.size(), longName) == 0)
			return "NFH Andere" + room.substr(longName.size());
		return "NFH " + room;
	}
} // namespace PhoneList
