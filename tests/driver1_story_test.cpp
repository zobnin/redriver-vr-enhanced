// Exercise the campaign dispatcher and its real save file with an owner's imported disc.
#include <algorithm>
#include <cstdarg>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>
#include "driver2.h"
#include "C/fmvplay.h"
#include "C/state.h"
#include "driver1/runtime/story.h"

namespace fs=std::filesystem;
namespace story=Driver1Story;
fs::path data, profile;
GameStates state;
std::set<int> missions, endings;
std::vector<int> movies;
std::set<std::string> visited;
bool completed;
int GameLevel, gCurrentMissionNumber, gHaveStoredData, gWantNight;
int wantedCar[2], wantedTimeOfDay, wantedWeather;
unsigned char NewLevel;
GAMETYPE GameType;

fs::path resource(const char* name) {
    std::string path(name);
    std::replace(path.begin(),path.end(),'\\','/');
    return data/path;
}
int FileExists(char* name) { return fs::is_regular_file(resource(name)); }
int LoadfileSeg(char* name,char* dest,int offset,int bytes) {
    std::ifstream f(resource(name),std::ios::binary);
    f.seekg(offset);
    f.read(dest,bytes);
    return int(f.gcount());
}
char* CityLevelFile(int) { static char name[]="D1PACK1/IVIEW.LEV"; return name; }
void GetGameProfilePath(char* path) { strcpy(path,profile.c_str()); }
void ResetCityType() {}
const char* QuestPrepareRide(int,bool) { return nullptr; }
void QuestPlayPhoneMessage(int) {}
bool PlayRender(RENDER_ARGS* args) {
    const int movie=args->Args[0].render-128;
    movies.push_back(movie);
    if (movie>=70 && movie<=72) endings.insert(movie);
    return true;
}
namespace Driver1::Credits {
bool launch() {
    if (completed) throw std::runtime_error("credits launched twice");
    completed = true;
    return true;
}
}
void QuestStoryError(const char* text) { throw std::runtime_error(text); }
void PsyX_Log_Error(const char* fmt,...) {
    va_list ap;
    va_start(ap,fmt);
    vfprintf(stderr,fmt,ap);
    va_end(ap);
}
void SetState(GameStates s,void*) { state=s; }
void check(bool ok,const char* text) { if (!ok) throw std::runtime_error(text); }

std::string snapshot() {
    std::ifstream f(profile/"driver1-story.dat",std::ios::binary);
    return {std::istreambuf_iterator<char>(f),{}};
}
void restore(const std::string& bytes) {
    std::ofstream(profile/"driver1-story.dat",std::ios::binary).write(bytes.data(),bytes.size());
    check(story::start(true)==nullptr,"Continue rejected a saved checkpoint");
    story::dispatch();
}
void explore() {
    const auto checkpoint=snapshot();
    check(!checkpoint.empty(),"missing checkpoint");
    if (completed) {
        check(story::checkpoint() == story::Checkpoint::complete, "final checkpoint did not unlock the credits");
        if (FileExists("D1PACK1/FMV/RENDER74.STR"))
            check(std::find(movies.begin(), movies.end(), 74) != movies.end(), "credits preceded the final film");
        movies.clear();
        completed = false;
        restore(checkpoint);
        check(completed && movies.empty() && snapshot() == checkpoint, "replaying credits changed progress or repeated a film");
        completed = false;
        std::set<int> stages;
        for (int number = story::base; number <= story::presidentsRun; ++number) {
            check(!story::replay(number) && story::replaying(), "completed campaign could not replay a job");
            story::dispatch();
            check(state == STATE_GAMELAUNCH && gCurrentMissionNumber == number, "replay launched the wrong job");
            check(story::finish(true) && story::save() && snapshot() == checkpoint, "replaying a job changed progress");
            // A replay continues through the job's untitled stages, then returns to the menu.
            for (int stage = 0; story::continueReplay(); ++stage) {
                check(stage < 3 && state == STATE_GAMELAUNCH && gCurrentMissionNumber > story::presidentsRun &&
                      stages.insert(gCurrentMissionNumber).second, "replay launched a wrong or repeated stage");
                check(story::finish(true) && story::save() && snapshot() == checkpoint, "replaying a stage changed progress");
            }
        }
        // The ladder never runs script 52.
        check(stages.size() == 11 && !stages.count(story::base + 52), "replays missed a later stage of a job");
        movies.clear();
        check(!story::replay(story::base + 3), "could not replay Case for a Key");
        story::dispatch();
        check(story::finish(true) && story::continueReplay() && gCurrentMissionNumber == story::base + 46 &&
              movies == std::vector<int>{24}, "Case for a Key did not continue to the exchange");
        check(story::finish(true) && story::continueReplay() && gCurrentMissionNumber == story::base + 47 &&
              movies == std::vector<int>({24, 65}), "the exchange did not continue to the boat chase");
        check(story::finish(true) && !story::continueReplay(), "the boat chase continued past its job");
        check(!story::replay(story::base + 3), "could not replay Case for a Key");
        story::dispatch();
        check(story::finish(false) && !story::continueReplay(), "a failed stage continued the replay");
        check(!story::replay(story::interview), "completed campaign could not replay the interview");
        story::dispatch();
        check(gCurrentMissionNumber == story::interview, "replay launched the wrong interview");
        return;
    }
    if (!visited.insert(checkpoint).second) return;
    check(story::checkpoint() == story::Checkpoint::active,"active campaign cannot resume");
    if (story::showRoom()) {
        const int count=story::choices();
        check(count>0 && count<=4,"unusable answerphone");
        for (int i=0;i<count;++i) {
            restore(checkpoint);
            check(story::showRoom() && story::choices()==count,"room lost on reload");
            check(story::choiceTitle(i)[0] && !story::choose(i),"invalid job");
            story::dispatch();
            explore();
        }
    } else {
        check(state==STATE_GAMELAUNCH,"expected mission launch");
        const int number=gCurrentMissionNumber;
        const auto* script=story::script(number);
        check(script && script->city==GameLevel,"wrong mission or city");
        if (GameLevel == CITY_LA)
            check(script->time == TIME_NIGHT && gWantNight, "Los Angeles job launched in daylight");
        missions.insert(number);
        restore(checkpoint);
        check(number==gCurrentMissionNumber,"retry loaded a different job");
        const bool optional=story::optionalFailure();
        check(story::finish(false),"failed job could not return");
        if (optional) { story::dispatch(); explore(); }
        else check(snapshot()==checkpoint,"failure advanced mandatory job");
        restore(checkpoint);
        check(story::finish(true),"unable to save completed job");
        const auto after=snapshot();
        check(story::save() && after==snapshot(),"manual save lost the next job");
        check(!story::start(true),"continue after success failed");
        story::dispatch();
        explore();
    }
}
int main(int argc,char** argv) {
    if (argc!=2) return 2;
    data=argv[1];
    if (!FileExists("D1PACK1/MISSION.BLK")) return 77;
    char dir[]="/tmp/redriver2-d1-story-XXXXXX";
    if (!mkdtemp(dir)) return 2;
    profile=dir;
    int status=0;
    try {
        check(story::installed() && story::checkpoint() == story::Checkpoint::none,"invalid installation or profile");
        check(!story::start(false),"new campaign could not start");
        story::dispatch();
        check(story::replay(story::base), "replay available before completing the campaign");
        check(gCurrentMissionNumber==story::interview,"new campaign skipped the interview");
        check(story::script(story::interview)->time==TIME_DAY,"garage lost its original lighting");
        const auto garage=snapshot();
        check(story::finish(false) && snapshot()==garage,"failed interview advanced the campaign");
        story::carriedTarget()={1,4200,-9000,3800,2,3};
        check(story::finish(true),"could not save the interview skip");
        story::playerCondition().damage=2000;
        story::targetCondition().panels[3]=1100;
        check(story::finish(true),"could not save car damage");
        auto legacy=snapshot();
        restore(legacy);
        check(story::playerCondition().damage==2000 && story::targetCondition().panels[3]==1100,"lost car damage");
        legacy.resize(16*sizeof(int)); // Version 2 preceded both car-condition records.
        const unsigned version=2;
        memcpy(legacy.data(),&version,sizeof(version));
        restore(legacy);
        const auto& target=story::carriedTarget();
        check(story::playerCondition().damage==0 && story::targetCondition().panels[3]==0,"legacy dents");
        check(target.valid && target.model==0 && target.colour==3 && target.x==4200 && target.z==-9000 &&
              target.heading==3800,"old checkpoint lost Jean-Paul's police car or its pose");
        check(story::showRoom() && story::choices()==1 && !strcmp(story::choiceTitle(0),"THE BANK JOB"),
              "reloading after the interview did not offer the first Miami job");
        restore(garage);
        explore();
        check(missions.size()==56,"unexpected number of reachable jobs and stages");
        if (FileExists("D1PACK1/FMV/RENDER70.STR"))
            check(endings==std::set<int>({70,71,72}),"missing ending");
        printf("Reloaded %zu checkpoints, reached %zu jobs and stages.\n",visited.size(),missions.size());
    } catch (const std::exception& e) {
        fprintf(stderr,"%s\n",e.what());
        status=1;
    }
    fs::remove_all(profile);
    return status;
}
