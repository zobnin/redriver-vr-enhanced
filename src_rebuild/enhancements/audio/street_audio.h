#pragma once

enum class StreetSound { water, railway, casino, rotor, patrolRotor, park, shops, industry, avenue, leaves, speech1, speech2, speech3, speech4, speech5, speech6, bell, latch, cart, gunshot1, gunshot2, gunshot3, count };
void QuestPrepareStreetAudio(int level);
void QuestStreetSound(StreetSound sound, float x, float y, float z, float gain, float pitch);
void QuestPositionAudio(unsigned source, float x, float y, float z);
void QuestStreetCue(StreetSound sound, float x, float y, float z, float gain, float range, float pitch);
void QuestVoiceTurn(unsigned tick, unsigned seed, unsigned speakerSeed, bool second, float x, float y, float z);
