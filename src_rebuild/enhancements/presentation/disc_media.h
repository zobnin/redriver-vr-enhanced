#pragma once

struct RENDER_ARGS;
bool QuestPlayMovies(const RENDER_ARGS& args);
unsigned int QuestLoadDiscVoice(int bank, int track);
void QuestPlayPhoneMessage(int message);
void SetSecondStoryDisc(const char* path);
bool QuestSelectStoryDisc(int disc);
const char* QuestPrepareStory();
