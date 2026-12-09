#pragma once

struct XYPAIR;
// Civilian model numbers remain the game's traffic and handling identities.
int Driver1BodyModel(int slot, int civilianModel, const int* modelOffsets);
int Driver1LegacyPlayerBody(int city, int model);
void LoadDriver1CarPages(int& sector, const XYPAIR* special, int count);
void UploadDriver1CarPages();
