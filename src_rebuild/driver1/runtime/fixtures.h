#pragma once
#include "C/objanim.h"

namespace Driver1 {
extern ANIMATED_OBJECT lights[26];
void clearFixtures();
void registerFixture(int model, const MODEL* mesh, const MODEL* geometry);
using LightVisitor = void (*)(CELL_OBJECT*, int, int, int, int, int);
void visitFixture(CELL_OBJECT* object, int type, bool lampsOn, LightVisitor signal, LightVisitor lamp);
} // namespace Driver1
