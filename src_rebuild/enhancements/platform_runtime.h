#pragma once

// Called before config.ini is read. Desktop uses the launch directory.
bool PrepareGameDirectory();
const char* GameProfileParent();
const char* GetEnhancementSaveDirectory();
// SDL reads from the filesystem on desktop and the asset root in the APK.
const char* EnhancementAssetRoot();
