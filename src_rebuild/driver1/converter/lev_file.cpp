#include "lev_file.h"

#include <climits>
#include <fstream>

bool LevFile::Load(const char* path)
{
	m_data.clear();
	m_lumps.clear();
	m_format = LEV_FORMAT_INVALID;

	std::ifstream input(path, std::ios::binary | std::ios::ate);
	const std::streamoff size = input.tellg();
	if (size < static_cast<std::streamoff>(sizeof(LUMP) + sizeof(OUT_CITYLUMP_INFO)) || size > INT_MAX)
		return false;
	m_data.resize(size);
	if (!input.seekg(0).read(m_data.data(), size))
		return false;

	if (At<LUMP>(0).type != LUMP_LUMPDESC)
		return false;

	m_lumpInfo = At<OUT_CITYLUMP_INFO>(sizeof(LUMP));

	const OUT_CITYLUMP_INFO& li = m_lumpInfo;
	const auto validSection = [size](int offset, int length, int minimum) {
		return offset >= 0 && offset % 4 == 0 && length >= minimum && offset <= size - length;
	};
	if (!validSection(li.loadtime_offset, li.loadtime_size, sizeof(LUMP) + 2 * sizeof(int)) ||
		!validSection(li.inmem_offset, li.inmem_size, sizeof(LUMP) + sizeof(int)))
		return false;

	// Driver 2 sub-lump lists start directly with LUMP_TEXTURENAMES (type, size); Driver 1 lists start with a lump count,
	// which can also be 5 (the small garage level): then the next word is a lump type again, never a lump size
	const int first = At<int>(li.loadtime_offset + sizeof(LUMP));
	const int second = At<int>(li.loadtime_offset + sizeof(LUMP) + sizeof(int));
	m_format = (first == LUMP_TEXTURENAMES && second != LUMP_TEXTURENAMES) ? LEV_FORMAT_DRIVER2 : LEV_FORMAT_DRIVER1;

	if (!WalkLumps(li.loadtime_offset + sizeof(LUMP), li.loadtime_offset + li.loadtime_size) ||
		!WalkLumps(li.inmem_offset + sizeof(LUMP), li.inmem_offset + li.inmem_size))
	{
		m_format = LEV_FORMAT_INVALID;
		m_lumps.clear();
		return false;
	}

	return true;
}

bool LevFile::WalkLumps(int offset, int end)
{
	int count = 255;

	if (m_format == LEV_FORMAT_DRIVER1)
	{
		count = At<int>(offset);
		if (count < 0) return false;
		offset += sizeof(int);
	}

	for (int i = 0; i < count; i++)
	{
		if (end - offset < (int)sizeof(LUMP))
			return false;

		const LUMP& lump = At<LUMP>(offset);
		if (lump.type == LUMP_END)
			break;

		offset += sizeof(LUMP);

		if (lump.size < 0 || lump.size > end - offset)
			return false;

		m_lumps.push_back({ lump.type, offset, lump.size });

		offset += lump.size;
		const int padding = (4 - offset % 4) % 4;
		if (padding > end - offset) return false;
		offset += padding;
	}

	return true;
}

const LevLump* LevFile::FindLump(int type, int index) const
{
	for (const LevLump& lump : m_lumps)
	{
		if (lump.type == type && index-- == 0)
			return &lump;
	}

	return nullptr;
}
