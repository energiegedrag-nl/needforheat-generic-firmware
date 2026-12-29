// Host test for include/util/dont_fragment.hpp: the flag is set and the IPv4 header checksum stays right.
#include <cstdio>
#include <cstring>

#include "util/dont_fragment.hpp"

static int failures = 0;
static void Check(bool ok, const char *what)
{
	if (!ok)
	{
		std::printf("FAILED: %s\n", what);
		failures++;
	}
}

// Sum of the header with its checksum: 0xFFFF when right.
static bool ChecksumRight(const uint8_t *header)
{
	uint32_t sum = 0;
	for (int i = 0; i < 20; i += 2)
		sum += (header[i] << 8) | header[i + 1];
	while (sum >> 16)
		sum = (sum & 0xFFFF) + (sum >> 16);
	return sum == 0xFFFF;
}

static void Fill(uint8_t *header, unsigned id, uint8_t flags, uint8_t offset)
{
	const uint8_t start[20] = {0x45, 0, 0, 44, static_cast<uint8_t>(id >> 8), static_cast<uint8_t>(id), flags, offset,
							   64, 6, 0, 0, 10, 197, 203, 142, 1, 1, 1, 1};
	std::memcpy(header, start, sizeof(start));
	uint32_t sum = 0;
	for (int i = 0; i < 20; i += 2)
		sum += (header[i] << 8) | header[i + 1];
	while (sum >> 16)
		sum = (sum & 0xFFFF) + (sum >> 16);
	header[10] = static_cast<uint8_t>(~sum >> 8);
	header[11] = static_cast<uint8_t>(~sum);
}

int main()
{
	uint8_t header[20];
	bool allRight = true;
	for (unsigned id = 0; id <= 0xFFFF; id++) // every value of the checksum
	{
		Fill(header, id, 0, 0);
		allRight = allRight && ChecksumRight(header) && DontFragment::SetFlag(header, sizeof(header)) &&
				   header[6] == 0x40 && header[7] == 0 && ChecksumRight(header);
	}
	Check(allRight, "flag set, checksum right");

	uint8_t copy[20];
	std::memcpy(copy, header, sizeof(copy));
	Check(!DontFragment::SetFlag(header, sizeof(header)) && std::memcmp(copy, header, sizeof(copy)) == 0, "already set");
	Fill(header, 7, 0x20, 0);
	Check(!DontFragment::SetFlag(header, sizeof(header)) && header[6] == 0x20, "first fragment");
	Fill(header, 7, 0, 185);
	Check(!DontFragment::SetFlag(header, sizeof(header)) && header[6] == 0, "last fragment");
	Fill(header, 7, 0, 0);
	Check(!DontFragment::SetFlag(header, 19), "too short");
	header[0] = 0x60;
	Check(!DontFragment::SetFlag(header, sizeof(header)), "IPv6");

	if (failures == 0)
		std::printf("dont_fragment: all tests passed\n");
	return failures == 0 ? 0 : 1;
}
