#pragma once

struct XYPAIR;
// Civilian model numbers remain the game's traffic and handling identities.
int Driver1BodyModel(int slot, int civilianModel, const int* modelOffsets);
int Driver1LegacyPlayerBody(int city, int model);
// The third page pair holds one detailed body besides the city's traffic pair.
bool Driver1SpareBodyPages(int body);
void LoadDriver1CarPages(int& sector, const XYPAIR* special, int count);
void UploadDriver1CarPages();
