#include "import.h"
#include "game_import.h"
#include "credits.h"
#include "credits_import.h"
#include "../disc/image.h"
#include "converter/d1_convert.h"
extern "C" {
#include <libavutil/mem.h>
#include <libavutil/sha.h>
}
#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <stdexcept>
#include <sys/file.h>
#include <sys/syscall.h>
#include <linux/fs.h>
#include <fcntl.h>
#include <unistd.h>

namespace fs = std::filesystem;
namespace {
using Bytes = std::vector<unsigned char>;
using std::runtime_error;
struct File {
    int fd;
    explicit File(const fs::path& path, int flags = O_RDONLY) : fd(open(path.c_str(), flags, 0600)) {
        if (fd < 0) throw runtime_error(path.string() + ": " + strerror(errno));
    }
    ~File() { close(fd); }
};
using PS1::Disc;
using PS1::readAt;
using PS1::le32;
std::string sha256(const Bytes& bytes) {
    std::unique_ptr<AVSHA, decltype(&av_free)> ctx(av_sha_alloc(), av_free);
    if (!ctx) throw std::bad_alloc();
    unsigned char digest[32];
    av_sha_init(ctx.get(), 256);
    av_sha_update(ctx.get(), bytes.data(), bytes.size());
    av_sha_final(ctx.get(), digest);
    char hex[65];
    for (unsigned i = 0; i < 32; ++i) snprintf(hex+2*i, 3, "%02x", digest[i]);
    return hex;
}
void verify(const Bytes& bytes, const char* expected, const char* name, const char* alternate = nullptr) {
    const auto hex = sha256(bytes);
    if (hex != expected && (!alternate || hex != alternate))
        throw runtime_error(std::string("Unsupported or damaged game resource: ") + name);
}
struct Resource { unsigned size; const char* sha; };
// The June and July 1999 US pressings of SLUS_008.42 differ in these files. The July
// executable links its data 0x340 bytes later, and its tables are otherwise unchanged.
// July adds a message to story script 23 and a command to script 35 and edits Miami
// and New York. The credits overlay, garage and frontend keep their tables in place.
struct Release {
    const char* exe;
    Resource missions, miami, newYork;
    const char *credits, *garage, *frontend;
    size_t dataShift;
    Driver1::CreditProgram creditProgram;
};
constexpr Release releases[] = {
    {"17e27942cada30c4a0b0811a70760a7b1a2814fc9913e9737cc3f955201b6a0e",
     {70692,"c29ea755a053e585dec2f0762168be2da7288a5ba14d4a026843c37dbf5df026"},
     {5036032,"563815953ce764f8794529cb94e425238d67fba925c2dc51c6e5a9e3384c172d"},
     {6854656,"1b11b061e31b42f6dd41208d95a4fe08c8de92cbee0064f3c1ee2befdb015746"},
     "3d3ddc97fce39c0d2e583c80d63eb00ec1513b960769ba5f814dbcb338755028",
     "186a0c3d57e3412a2a62e5506f310f4a7adcaae9c62bafd7270d1ddf602758be",
     "6b1909d9fca26ae6b3e3cbf9ba8f2eec1e5eb17af80e5f603b5a1ffe55955b71",
     0, {0x246d8, 0x964c8, 0x96d98, 0x9ad64, 0x98610}},
    {"51b383d5a6c9f4fe3151b30833596b5c37ff602e7281926439856bd95db552ed",
     {70736,"7ded8de5bd6db4105df576ae41ada24bf63cae747623e6d4a05d69d98cbd8185"},
     {5060608,"9ceac7018a7de971eecd8d3f48a1282f69a851ef417a2ad83aa518d1b7511d5c"},
     {6854656,"2ea520f5ff79bb73cda2b92b08d1c2c0f7b9d70797a2d0256789d6d75c33eb9c"},
     "9f2c5905baa6f587cd10d33f7a82f0a3acc84c69bb3639f6d945dedf66b5365d",
     "14bc3ec3a95612aa67b488f3162e342d266f504355eeccc9f5f86833019ab376",
     "48c8fc35572e1917620ce4ea73b89e74f58e6e2eafbb76642b5ec88a38c3d641",
     0x340, {0x24754, 0x96808, 0x970d8, 0x9b0a4, 0x98950}}
};
static_assert(Driver1::missionArchiveLimit == 70736);
void save(const fs::path& path, const Bytes& data) {
    std::ofstream f(path, std::ios::binary);
    f.write(reinterpret_cast<const char*>(data.data()), data.size());
    f.close();
    if (!f) throw runtime_error("Cannot write " + path.string());
}
void importCredits(const Disc& disc, int fd, const Release& release, const fs::path& pack) {
    const auto overlay = disc.resource({"DRIVER", "CRED.BIN"}, 79992);
    verify(overlay, release.credits, "CRED.BIN");
    // The US credits overlay links its string pointers at 0x1e0000. Import its data table only.
    Bytes lines;
    int scroll = 384;
    for (int i = 0; i < Driver1::creditLineCount; ++i) {
        const auto* row = overlay.data() + 0x1adc + i * 8;
        Driver1::CreditLine line{};
        line.type = row[0];
        line.style = row[2];
        line.advance = overlay[0x1ac8 + 4 * line.type];
        scroll += line.advance;
        if (line.type <= Driver1::CreditLine::textBigGap) {
            const auto* name = overlay.data() + (le32(row + 4) - 0x1e0000);
            snprintf(line.name, sizeof(line.name), "%s", reinterpret_cast<const char*>(name));
        }
        const auto* bytes = reinterpret_cast<const unsigned char*>(&line);
        lines.insert(lines.end(), bytes, bytes + sizeof(line));
    }
    save(pack / "CREDITS.BIN", lines);
    const auto faces = disc.resource({"DRIVER", "GFX", "FACES.TEX"}, 216612);
    verify(faces, "c8ad48d3470cc95757330e29f1b0c5563f8d9e56c7faeca0fbd956be01b8fee8", "FACES.TEX");
    save(pack / "FACES.TEX", faces);
    const auto replay = disc.resource({"DRIVER", "REPLAYS", "CREDITS.R"}, 13380);
    verify(replay, "176b20e49750f373bbf10fa66e9e59d605fa859a31dd5601f9d3b5c3544b4329", "CREDITS.R");
    save(pack / "CREDITS.R", replay);
    Driver1::importCreditDrive(fd, pack, scroll / 2 + 1, release.creditProgram);
}
void importFlybys(const Disc& disc, const fs::path& dest) {
    fs::create_directory(dest);
    Bytes all;
    for (int id = 1; id <= 44; ++id) {
        if (id == 18) continue; // Taxi! starts directly in the car.
        const auto name = "FB" + std::to_string(id) + ".FB";
        const auto entry = disc.find({"DRIVER", "FB", std::to_string(id / 10), name});
        if (!entry) throw runtime_error("Missing " + name);
        const auto data = disc.read(*entry, 1028);
        all.insert(all.end(), data.begin(), data.end());
        save(dest / name, data);
    }
    verify(all, "26e93d41795411e5b6cfdbb573331758ce8f1b8103fe359c0bc0d2e6cb7e23af", "mission flybys");
}
// The US frontend maps answerphone message numbers to eight-channel MV banks.
// Import only the audio sectors for each recording, with their XA subheaders.
void importMessages(const Disc& disc, int fd, const char* frontend, const fs::path& dest) {
    const auto menu=disc.resource({"DRIVER","FRONTEND.BIN"},78600);
    verify(menu,frontend,"FRONTEND.BIN");
    fs::create_directory(dest);
    for (int bank=0;bank<5;++bank) {
        const auto name="MV"+std::to_string(bank+1)+".XA";
        const auto extent=disc.find({"DRIVER","XA",name});
        if (!extent) throw runtime_error("Missing "+name);
        std::array<Bytes,8> tracks;
        const uint64_t start=uint64_t(extent->sector)*2352, sectors=(uint64_t(extent->size)+2047)/2048;
        if (start+sectors*2352>uint64_t(disc.size())) throw runtime_error("Incomplete "+name);
        std::array<unsigned char,2352*32> block;
        for (uint64_t pos=0;pos<sectors;) {
            const auto count=std::min<uint64_t>(32,sectors-pos);
            readAt(fd,block.data(),count*2352,start+pos*2352);
            for (unsigned i=0;i<count;++i) {
                const auto* sector=block.data()+2352*i;
                if ((sector[18]&4) && sector[17]<8) {
                    auto& track=tracks[sector[17]];
                    track.insert(track.end(),sector,sector+2352);
                }
            }
            pos+=count;
        }
        for (int msg=1;msg<=41;++msg) {
            const unsigned track=le32(menu.data()+0xf0f0+4*msg);
            if (track/8==unsigned(bank) && !tracks[track%8].empty())
                save(dest/("ANS"+std::to_string(msg)+".XA"),tracks[track%8]);
        }
    }
}
// These US event descriptors point into the PS-X EXE at linked addresses.
// Each path starts with two sentinels and ends with a pair of the same value.
// File offsets are those of the June pressing; shift moves them to another.
void importExecutableData(const Bytes& exe, size_t shift, const fs::path& pack) {
    // The June SLUS_008.42 loads six banks of eight 100-byte cosmetics from 0x85098.
    // The twelve shared chassis contact points immediately follow the last bank.
    const auto first = exe.begin() + 0x75898 + shift;
    save(pack / "CARS.BIN", Bytes(first, first + 6 * 8 * 100 + 12 * 8));
    const auto dest = pack / "EVENTS";
    fs::create_directory(dest);
    struct EventFile { size_t offset; const char* file; };
    constexpr EventFile events[] = {{0x79d64,"MONORAIL1"}, {0x79fbc,"METRO1"}, {0x79ff8,"METRO2"},
                                    {0x7a034,"SPEEDBOAT"}, {0x7a070,"HELICOPTER"},
                                    {0x7a0ac,"TRAM1"}, {0x7a0e8,"TRAM2"}, {0x7a124,"TRAM3"},
                                    {0x7a160,"TRAM4"}, {0x7a19c,"TRAM5"}, {0x7a1d8,"TRAM6"}};
    for (const auto& event : events) {
        const auto* definition=exe.data()+event.offset+shift;
        // Load address 0x10000, executable header 0x800.
        const auto* point=exe.data()+le32(definition)-0xf800+8;
        Bytes path{definition[10],definition[11],definition[48],definition[49]};
        while (le32(point)!=0xffffff) {
            path.insert(path.end(),point,point+8);
            point+=8;
        }
        save(dest/(std::string(event.file)+".BIN"),path);
    }
    // Ambient objects from the Miami and Los Angeles event lists, which the runtime moves
    // with the PS1 rules. Each record: model name[12], flags, speed, height, the X/Y/Z
    // angles, the delay at the end of the path, the point count and the X/Z points.
    struct CityEvents { const char* file; std::initializer_list<size_t> offsets; };
    const CityEvents lists[] = {
        {"MIAMI", {0x79da0,0x79ddc,0x79e18,0x79e54,0x79e90,0x79ecc,0x79f08,0x79f44,0x79f80,0x7a214}},
        {"LA", {0x7a28c,0x7a250}}};
    for (const auto& list : lists) {
        Bytes out;
        auto put16=[&](unsigned v){ out.push_back(v&255); out.push_back(v>>8&255); };
        auto put32=[&](unsigned v){ put16(v&0xffff); put16(v>>16); };
        put32(unsigned(list.offsets.size()));
        for (const size_t offset : list.offsets) {
            const auto* definition=exe.data()+offset+shift;
            const char* name=reinterpret_cast<const char*>(exe.data()+le32(definition+12)-0xf800);
            char model[12]{};
            strncpy(model,name,sizeof(model)-1);
            out.insert(out.end(),model,model+sizeof(model));
            put32(le32(definition+4));
            out.insert(out.end(),definition+10,definition+12);
            out.insert(out.end(),definition+48,definition+50);
            out.insert(out.end(),definition+32,definition+38);
            out.insert(out.end(),definition+46,definition+48);
            Bytes points;
            for (const auto* point=exe.data()+le32(definition)-0xf800+8; le32(point)!=0xffffff; point+=8)
                points.insert(points.end(),point,point+8);
            put16(unsigned(points.size()/8));
            put16(0);
            out.insert(out.end(),points.begin(),points.end());
        }
        save(dest/(std::string(list.file)+".BIN"),out);
    }
}
Bytes panorama(const Bytes& sky, const Driver1::City& city) {
    // Original tiles are 64 x 42, 4bpp BMP. Each tile gets its own PSX CLUT.
    Bytes output(3 * 65536);
    for (int set = 0; set < 3; ++set) {
        auto* atlas = output.data() + set * 65536;
        for (int tile = 0; tile < 12; ++tile) {
            auto* bmp = sky.data() + le32(sky.data() + 4 * (city.sky[set] * 12 + tile));
            int row = tile / 4, col = tile % 4;
            for (int i=0; i<16; ++i) {
                auto* rgb = bmp + 54 + i * 4;
                unsigned color = 0x8000 | (rgb[0] >> 3) << 10 | (rgb[1] >> 3) << 5 | rgb[2] >> 3;
                auto* dst = atlas + 256*(252+row) + 32*col + 2*i;
                dst[0] = color & 255; dst[1] = color >> 8;
            }
            for (int y=0; y<42; ++y) {
                auto* src = bmp + le32(bmp+10) + (41-y)*32;
                auto* dst = atlas + (row*84 + y*2)*256 + col*64;
                for (int x=0; x<64; ++x)
                    dst[x] = dst[x+256] = 17*((src[x/2] >> ((1-x%2)*4)) & 15);
            }
        }
    }
    return output;
}
// Miami and New York come from the release.
constexpr Resource levels[] = {
    {},
    {7264256,"cd2a7c991e87463eb20ba9ea7b1dd1b7e2e7ed9ffd19b42452b9daafd5cd20d2"},
    {5627904,"b6e3f6fa7d48a169b8fcd256ad6819c7f509a73246e72d29ebe0e6b15fecfeb5"},
    {},
    {929792,"02b8a22187209b3a86cc24984821bae2d7e9a6ae3d54c5d7d42c8433817e403c"},
    {841728,"77bb01cef7e1f7a3cd7fa31012742d1ecc318dc157b8932fa0f71cbb13c32f3a"},
    {917504,"dedcd94a128f08d506e49c476b55b570b869a8cee13e2d7ce1a713c38e89f465"}
};
constexpr Resource chicago{10915840,"6e45900ed6d89f1cad0783fa38c419810ae4056a9805ceaac5a0a989fdf963cc"};
constexpr char alternateChicago[] = "7bda219b6d4f2b0f347227bd4e7764755d7c64c23e1502e5776d6a33cd4137c0";
// Every size, digest and executable offset here belongs to a US pressing. Name any
// other release at once rather than at its first differing file.
void requireUsRelease(const Disc& disc) {
    auto boot = PS1::bootExecutable(disc);
    std::transform(boot.begin(), boot.end(), boot.begin(), [](unsigned char c) { return char(toupper(c)); });
    if (boot == "SLUS_008.42") return;
    if (!disc.find({"DRIVER","MISSIONS","MISSION.BLK"}))
        throw runtime_error("Not a Driver disc (boots " + boot + "). Choose the US Driver disc, SLUS_008.42.");
    const auto prefix = boot.substr(0, 4);
    const char* region = prefix == "SLES" || prefix == "SCES" ? "European " :
                         prefix == "SLPS" || prefix == "SLPM" || prefix == "SCPS" ? "Japanese " : "";
    throw runtime_error(std::string("The ") + region + "Driver disc " + boot +
                        " is not supported. Import the US disc, SLUS_008.42.");
}
const Release& identifyRelease(const Bytes& exe) {
    const auto hex = sha256(exe);
    for (const auto& release : releases)
        if (hex == release.exe) return release;
    throw runtime_error("Unsupported or damaged game resource: SLUS_008.42");
}
struct Work {
    fs::path path;
    explicit Work(fs::path parent) {
        auto name = (parent / ".d1-import-XXXXXX").string();
        if (!mkdtemp(name.data())) throw runtime_error("Cannot create import directory");
        path = name;
    }
    ~Work() { std::error_code ec; if (!path.empty()) fs::remove_all(path, ec); }
};
}
std::string Driver1::importDisc(int fd, const std::string& dataRoot, const std::string& donor) {
    try {
        const fs::path root(dataRoot), parent = root / "DRIVER2";
        Disc disc(fd);
        requireUsRelease(disc);
        const auto exe = disc.resource({"SLUS_008.42"}, 555008);
        const auto& release = identifyRelease(exe);
        const auto sky = disc.resource({"DRIVER","DATA","SKY.BIN"}, 228988);
        verify(sky, "5759046d17e8b9c47aaf4ac2c0a1305387292503f3e373a890615e3410a5aabf", "SKY.BIN");
        auto music = disc.resource({"DRIVER","SOUND","MUSIC.BIN"}, 886840);
        verify(music, "771339d7f2b3fffd464edaa66dbd4b3726734e4e9996d078d55b08beddb8e3c6", "MUSIC.BIN");
        fs::create_directories(parent);
        File lock(parent / ".d1-import.lock", O_CREAT | O_RDWR);
        if (flock(lock.fd, LOCK_EX) < 0) throw runtime_error("Cannot lock import directory");
        // All published inputs are content-verified. A new converter format gets a new pack name.
        const auto pack = parent / "D1PACK1";
        Work work(parent);
        fs::path donorPath = donor.empty() ? parent / "LEVELS/CHICAGO.LEV" : fs::path(donor);
        if (donor.empty() && !fs::exists(donorPath)) donorPath = root / "install/Driver2CD1.bin";
        File source(donorPath);
        Bytes donorData;
        if (fs::file_size(donorPath) == chicago.size) {
            donorData.resize(chicago.size);
            readAt(source.fd, donorData.data(), donorData.size(), 0);
        } else donorData = Disc(source.fd).resource({"DRIVER2","LEVELS","CHICAGO.LEV"}, chicago.size);
        verify(donorData, chicago.sha, "CHICAGO.LEV", alternateChicago);
        auto scratch = work.path / "source.tmp";
        save(scratch, donorData);
        LevFile base;
        if (!base.Load(scratch.c_str())) throw runtime_error("Cannot read Chicago donor");
        save(work.path / "MUSIC.BIN", music);
        // PS1 dent zones for the driveable bodies, police and civilian traffic.
        static constexpr struct { const char* file; const char* sha; } dents[] = {
            {"DTM.BIN","28473289035027825629c9ad63664fc08094741a017b3c32ddcbd60297ea25fa"},
            {"DTF.BIN","09771c573e15bdadee5e9c55fa4db09394548d2e0390c26ffae7551b05cdb556"},
            {"DTL.BIN","dd5436fb7def3e2a1c587e4fb2c4610ec102a201c2052378bb150408e7cc2ba9"},
            {"DTN.BIN","098879f8be151725540c759bff2a8b94851f02bec927590191319d75acaf268a"},
            {"DTC.BIN","950b3371d560b240f3ab03dbe7983f677fc7d0720a281dfa81ec4010b8b01916"},
            {"DTI.BIN","43773a37bfe5be1c8563902877e8c2b2c5ead76d268d0d450c6cf069b3da542a"}
        };
        for (const auto& dent : dents) {
            const auto data = disc.resource({"DRIVER",dent.file}, 6484);
            verify(data, dent.sha, dent.file);
            save(work.path / dent.file, data);
        }
        auto games = disc.resource({"DRIVER","MISSIONS","MISSION.BLK"}, release.missions.size);
        verify(games, release.missions.sha, "MISSION.BLK");
        save(work.path / "MISSION.BLK", games);
        importExecutableData(exe, release.dataShift, work.path);
        importCredits(disc, fd, release, work.path);
        importFlybys(disc, work.path / "FLYBY");
        const auto ladder = disc.resource({"DRIVER","DATA","MLADDER.PSX"}, 3816);
        verify(ladder, "29f918c2ece426c8409589d850b29a45750031eeedf7c323e359bf3da5d9bcb4", "MLADDER.PSX");
        save(work.path / "MLADDER.PSX", ladder);
        const auto garage = disc.resource({"DRIVER","IVIEW.BIN"}, 17120);
        verify(garage, release.garage, "IVIEW.BIN");
        save(work.path / "IVIEW.BIN", garage);
        auto voices = disc.resource({"DRIVER","SOUND","VOICES.BLK"}, 1102180);
        verify(voices, "47e3df2374d3117f0304d91b7cd11dd25e2b9f54a428789878907f2a5a61d8ee", "VOICES.BLK");
        save(work.path / "VOICES.BLK", voices);
        // Raw Mode 2 sectors retain the interleaved STR video and XA sound.
        if (disc.stride() == 2352) {
            importMessages(disc,fd,release.frontend,work.path / "PHONE");
            fs::create_directory(work.path / "FMV");
            for (int id = 0; id <= 74; ++id) {
                const auto name = "RENDER" + std::to_string(id) + ".STR";
                auto extent = disc.find({"DRIVER","NFMV",std::to_string(id / 10),name});
                if (!extent) continue;
                int64_t start = int64_t(extent->sector) * 2352;
                int64_t length = ((int64_t(extent->size) + 2047) / 2048) * 2352;
                if (start + length > disc.size()) throw runtime_error("Incomplete " + name);
                std::ofstream out(work.path / "FMV" / name, std::ios::binary);
                std::array<char, 65536> block;
                while (length) {
                    const size_t n = std::min<int64_t>(length, block.size());
                    readAt(fd, block.data(), n, start);
                    out.write(block.data(), n);
                    start += n;
                    length -= n;
                }
                out.close();
                if (!out) throw runtime_error("Cannot write " + name);
            }
        }
        auto chases = disc.resource({"DRIVER","REPLAYS","REPLAY.BLK"}, 1123748);
        verify(chases, "4591bb2f969f37802474060ab961b4919a699ac5bbf041fece2520e2dbce50dd", "REPLAY.BLK");
        save(work.path / "REPLAY.BLK", chases);
        for (int script = 56; script < 114; ++script) {
            if (!drivingGame(gameBase + script)) continue;
            auto game = readDrivingGame(games, script);
            const auto* bytes = reinterpret_cast<const unsigned char*>(&game);
            save(work.path / ("G" + std::to_string(script) + ".BIN"), Bytes(bytes, bytes + sizeof(game)));
        }
        for (unsigned i=0; i<std::size(cities); ++i) {
            const auto& city = cities[i];
            const auto& source = i == CITY_MIAMI - CITY_MIAMI ? release.miami :
                                 i == CITY_NEWYORK - CITY_MIAMI ? release.newYork : levels[i];
            auto data = disc.resource({"DRIVER","LEVELS",city.discFile}, source.size);
            verify(data, source.sha, city.discFile);
            save(scratch, data);
            LevFile level, converted;
            LevWriter writer;
            std::string log;
            fs::path dest = work.path / (std::string(city.file) + ".LEV");
            if (!level.Load(scratch.c_str()) || !D1Dlc_ConvertLev(level, base, CITY_MIAMI + i, writer, log))
                throw runtime_error(std::string("Conversion failed for ") + city.name + "\n" + log);
            if (i == CITY_GARAGE - CITY_MIAMI) {
                LevFile losAngeles;
                if (!losAngeles.Load((work.path / "LA.LEV").c_str()) || !D1Dlc_AddGarageCar(level, losAngeles, writer))
                    throw runtime_error("Cannot match the garage car to its disc textures");
            }
            if (!writer.Write(dest.c_str()) || !converted.Load(dest.c_str()) || !D1Dlc_CheckLev(converted, log))
                throw runtime_error(std::string("Conversion failed for ") + city.name + "\n" + log);
            save(work.path / (std::string(city.file) + ".RAW"), panorama(sky, city));
        }
        fs::remove(scratch);
        // Keep a real directory so backup tools and adb can copy it directly. On
        // Linux and Android renameat2 can replace a complete nonempty pack atomically.
        if (fs::exists(pack)) {
            if (syscall(SYS_renameat2, AT_FDCWD, work.path.c_str(), AT_FDCWD, pack.c_str(), RENAME_EXCHANGE) < 0)
                throw runtime_error(std::string("Cannot replace installed city pack: ") + strerror(errno));
        } else {
            fs::rename(work.path, pack);
            work.path.clear();
        }
        return {};
    } catch (const std::exception& e) { return e.what(); }
}
