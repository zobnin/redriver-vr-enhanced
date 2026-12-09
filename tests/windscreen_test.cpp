#undef NDEBUG
#include <cassert>
#include <cmath>
#include "windscreen.h"

using namespace Windscreen;

int main() {
    Glass glass;
    glass.height = .42f;
    glass.add({0,1,2},{0,0},{1,0},{0,.42f});
    glass.add({2,1,3},{0,.42f},{1,0},{.97f,.42f});
    glass.fitWipers();
    const QuestEyePoint left[]{{0,0,9},{1,0,9},{0,.42f,10},{.97f,.42f,10}};
    QuestEyePoint right[4];
    for (int i=0; i<4; ++i) right[i]={left[i].x-.06f,left[i].y,left[i].z};
    const auto blade=[](QuestEyePoint a, QuestEyePoint b, QuestEyePoint c) {
        for (const auto& p : {a,b,c}) assert(p.y>=-.00001f && p.y<=.42001f);
    };
    std::vector<Vertex> start,end,otherEye;
    int strokesRemovingBeads=0;
    for (int t=0; t<120; ++t) {
        step(&glass,0,32,t==0);
        start.clear(); end.clear(); otherEye.clear();
        project(glass,left,{},0,start,blade);
        project(glass,left,{},1,end,blade);
        project(glass,right,{},1,otherEye,blade);
        assert(end.size()<=start.size() && end.size()==otherEye.size());
        if (!end.empty() && end.size()<start.size()) ++strokesRemovingBeads;
        for (size_t i=0; i<end.size(); ++i) {
            assert(std::abs(end[i].eye.x-otherEye[i].eye.x-.06f)<.00001f);
            assert(end[i].eye.y==otherEye[i].eye.y && end[i].shape.x==otherEye[i].shape.x);
        }
    }
    assert(strokesRemovingBeads>10);
    for (int t=0; t<200; ++t) step(&glass,0,-1,false);
    end.clear();
    project(glass,left,{},1,end,blade);
    assert(end.empty());
    step(&glass,0,32,false);
    forget(glass);
    project(glass,left,{},1,end,blade);
    assert(end.empty());
}
