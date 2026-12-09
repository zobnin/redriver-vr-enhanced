#pragma once

#include <vector>
#include <psx/libgte.h>

struct PEDESTRIAN;

enum class StreetJob {
    none,
    sweeper,
    hitchhiker,
    porter,
    photographer,
    reader,
    angler,
    count,
    carryParcel,
    pushCar,
    repair,
    shooting
};

struct StreetPerformance {
    StreetJob job{};
    float tick{}, attention{}, castDistance{}, waterY{}, bend{};
    unsigned umbrella{}; // Zero or one of four canopy colours.
};

bool QuestStreetJobActive(StreetJob job);

struct JobPoint {
    float x{}, y{}, z{};
    JobPoint operator+(JobPoint b) const { return {x + b.x, y + b.y, z + b.z}; }
    JobPoint operator-(JobPoint b) const { return {x - b.x, y - b.y, z - b.z}; }
    JobPoint operator*(float k) const { return {x * k, y * k, z * k}; }
};
struct JobFace {
    JobPoint corners[4];
    unsigned colour;
};
struct JobHands {
    JobPoint left{}, right{};
    float leftWeight{}, rightWeight{};
};

struct Delivery {
    float position{}, bend{};
    bool outbound{}, moving{}, carrying{}, atOrigin{};
};
Delivery QuestDelivery(float tick);
float QuestBroomStroke(float tick);
StreetPerformance QuestStreetPerformance(const PEDESTRIAN& ped, float fraction);
void QuestDrawParcelStacks(const PEDESTRIAN& ped, const StreetPerformance& performance);
void QuestBeginSeatActivity(PEDESTRIAN& ped);
JobHands QuestBuildJobArt(const StreetPerformance& action, JobPoint shoulders, std::vector<JobFace>& faces);
void QuestBuildHitchThumb(std::vector<JobFace>& faces, JobPoint fist, float weight);
JobPoint QuestBuildUmbrella(std::vector<JobFace>& faces, JobPoint shoulders, unsigned colour);
void QuestCrate(std::vector<JobFace>& faces, JobPoint centre);

void QuestDrawJobFaces(const std::vector<JobFace>& faces, const MATRIX& rotation, JobPoint eyeOrigin);
void QuestDrawDelivery(const VECTOR_NOPAD& pickup, const VECTOR_NOPAD& drop, int yaw, float tick);

enum class StreetObject { crate, manhole, taxiSign };
void QuestDrawStreetObject(StreetObject kind, const MATRIX& orientation, const VECTOR& position);
