#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include "driver2.h"
#include "C/system.h"
#include "disc_text.h"

// Port controls and HUD messages for disc-only installations. Loose language
// packs still provide the user's selected translation when installed.
void InitDiscGameLabels() {
    static char labels[][40] = {
        "Damage","Felony","Distance","Best","Cone","Gate","Check","Cones","Gates","Checks","-1 second",
        "Flags","Lap","Flag captured!","Draw","Well done!","Caught!","Tape full","Demo","Fast forward","Auto director",
        "Please wait","Insert disc 1","Insert disc 2","Insert a disc","Wrong disc","Checking disc",
        "Are you sure?","Paused","Mission complete","Mission failed","Game over","High scores","Enter name",
        "Quit game?","Loading settings","Load failed","No save found","Saving settings","Save failed",
        "Loading progress","Saving progress","OK","Yes","No","Save game","Save replay","Continue","Map","Restart",
        "Sound volume","Music volume","Film director","Quick replay","Exit","Back","Rotate","Move","Skip scene",
        "Retry mission","Play again","Score table","Enter score","Connect controller 1","Connect controller 2",
        "Check controller 1","Check controller 2","Player 1","Player 2","Name","Time","No secrets","Mountain track",
        "Circuit","Invincibility","Immunity","Gallery","Mini cars","Pause","Play","Auto director","Fast forward",
        "Next frame","Rewind","Add camera","Edit camera","In car","Chase camera","Tripod camera","Move camera start",
        "Delete camera","Accept","Car or pursuer","Move camera","Lock to car","Rotate","Zoom","Getaway",
        "Time of day","Weather","Dusk","Day","Dawn","Night","Clear","Rain","Wet"
    };
    static_assert(std::size(labels) == GTXT_Wet+1);
    std::fill_n(gGameLangTable, MAX_LANGUAGE_TEXT, (char*)"");
    for (unsigned i=0; i<std::size(labels); ++i) gGameLangTable[i] = labels[i];
}

bool InitDiscMissionNames() {
    static char names[MTXT_Flamengo+1][32];
    std::fill_n(gMissionLangTable, MAX_LANGUAGE_TEXT, (char*)"");
    for (int i=0; i<=MTXT_Flamengo; ++i) gMissionLangTable[i] = names[i];
    const char* cities[] = {"Chicago","Havana","Las Vegas","Rio de Janeiro"};
    for (int i=0; i<4; ++i) snprintf(names[i],sizeof(names[i]),"%s",cities[i]);
    for (int i=4; i<=MTXT_Flamengo; ++i) {
        if (i < MTXT_RedRiver) snprintf(names[i],sizeof(names[i]),"Mission %d", i-MISSION_NAMES_START+1);
        else if (i < MTXT_Downtown) snprintf(names[i],sizeof(names[i]),"Scene %d", i-MTXT_RedRiver+1);
        else snprintf(names[i],sizeof(names[i]),"Area %d", i-MTXT_Downtown+1);
    }
    CdlFILE info{};
    char path[80];
    snprintf(path, sizeof(path), "\\%sFRONTEND.BIN;1", gDataFolder);
    if (!CdSearchFile(&info,path) || !info.size || info.size > 512*1024) return false;
    std::vector<unsigned char> overlay(info.size);
    if (LoadfileSeg("FRONTEND.BIN", reinterpret_cast<char*>(overlay.data()), 0, info.size) != int(info.size)) return false;
    // In the PS1 front-end overlay the 64 area pointers (two per city and
    // game mode) are followed by 5 cheats, 28 scene titles and 37 missions.
    // Repeated area references identify the table independently of language.
    constexpr int areaCount=64, scenes=69, missions=scenes+28, count=missions+37;
    for (size_t pos=0; pos+count*4<=overlay.size(); pos+=4) {
        std::array<const char*,count> table{};
        std::array<const char*, MTXT_Flamengo+1> areas{};
        int index=0;
        for (; index<count; ++index) {
            const auto* p=overlay.data()+pos+4*index;
            uint32_t addr=(uint32_t(p[0]) | uint32_t(p[1])<<8 | uint32_t(p[2])<<16 | uint32_t(p[3])<<24) & 0x1fffffff;
            constexpr uint32_t base=0x1c0000;
            if (addr < base || addr-base >= pos) break;
            const auto* str=overlay.data()+addr-base;
            size_t len=0;
            while (len < 32 && addr-base+len < pos && str[len] >= 32 && str[len] != '%') ++len;
            if (!len || len >= 32 || addr-base+len >= pos || str[len]) break;
            table[index]=reinterpret_cast<const char*>(str);
            if (index < areaCount) {
                auto& ref=areas[Driver2AreaTextId(index)];
                if (ref && ref!=table[index]) break;
                ref=table[index];
            }
        }
        if (index != count || table[0]==table[1] || table[scenes]==table[missions]) continue;
        for (int i=0; i<areaCount; ++i) strcpy(names[Driver2AreaTextId(i)],table[i]);
        for (int i=0; i<28; ++i) strcpy(names[MTXT_RedRiver+i],table[scenes+i]);
        for (int i=0; i<37; ++i) strcpy(names[MISSION_NAMES_START+i],table[missions+i]);
        return true;
    }
    return false;
}
