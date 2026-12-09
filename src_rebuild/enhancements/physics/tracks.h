#pragma once

bool QuestBeginRideTracks(int city);
// Positions come from wheel contacts, in physics coordinates (Y up).
void QuestAddTrack(const VECTOR_NOPAD& left, const VECTOR_NOPAD& right, const VECTOR_NOPAD& endLeft,
                   const VECTOR_NOPAD& endRight, int surface);
void QuestFlushTracks();
void QuestDrawTracks();
