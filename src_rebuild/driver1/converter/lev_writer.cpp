#include "lev_writer.h"

#include "d1_util.h"
#include <utility>

void LevWriter::AddLump(int section, int type, const void* data, int size)
{
	LevBlob blob;
	blob.type = type;
	Put(blob.data, data, size);

	(section == LEV_SECTION_LOADTIME ? loadtime : inmem).push_back(std::move(blob));
}

// LUMP{sectionType,size} + 4-byte aligned sub-lumps + LUMP{255,0}, padded to a sector
static std::vector<char> BuildSection(int sectionType, const std::vector<LevBlob>& lumps)
{
	std::vector<char> body;

	for (const LevBlob& lump : lumps)
	{
		Put<int>(body, lump.type);
		Put<int>(body, (int)lump.data.size());
		Put(body, lump.data.data(), lump.data.size());
		body.resize((body.size() + 3) & ~3, 0);
	}

	Put<int>(body, LUMP_END);
	Put<int>(body, 0);

	std::vector<char> section;
	Put<int>(section, sectionType);
	Put<int>(section, (int)body.size());
	Put(section, body.data(), body.size());

	section.resize((section.size() + LEV_SECTOR_SIZE - 1) / LEV_SECTOR_SIZE * LEV_SECTOR_SIZE);
	return section;
}

bool LevWriter::Build(std::vector<char>& out) const
{
	std::vector<char> loadtimeSection = BuildSection(LUMP_LOADTIME_DATA, loadtime);
	std::vector<char> inmemSection = BuildSection(LUMP_INMEMORY_DATA, inmem);

	if (tpages.size() % LEV_SECTOR_SIZE || spool.size() % LEV_SECTOR_SIZE)
		return false;

	OUT_CITYLUMP_INFO info;
	info.loadtime_offset = LEV_SECTOR_SIZE;
	info.loadtime_size = (int)loadtimeSection.size();
	info.tpage_offset = info.loadtime_offset + info.loadtime_size;
	info.tpage_size = (int)tpages.size();
	info.inmem_offset = info.tpage_offset + info.tpage_size;
	info.inmem_size = (int)inmemSection.size();
	info.spooled_offset = info.inmem_offset + info.inmem_size;
	info.spooled_size = (int)spool.size();

	out.clear();
	Put<int>(out, LUMP_LUMPDESC);
	Put<int>(out, LEV_SECTOR_SIZE - (int)sizeof(LUMP));
	Put(out, &info, sizeof(info));

	while (out.size() < LEV_SECTOR_SIZE)
		Put(out, "DES!", 4);

	Put(out, loadtimeSection.data(), loadtimeSection.size());
	Put(out, tpages.data(), tpages.size());
	Put(out, inmemSection.data(), inmemSection.size());
	Put(out, spool.data(), spool.size());

	return true;
}

bool LevWriter::Write(const char* path) const
{
	std::vector<char> data;
	if (!Build(data))
		return false;

	FILE* fp = fopen(path, "wb");
	if (!fp)
		return false;

	bool ok = fwrite(data.data(), 1, data.size(), fp) == data.size();
	return fclose(fp) == 0 && ok;
}
