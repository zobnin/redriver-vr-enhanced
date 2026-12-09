#pragma once
// Internal normalized tracks made from a 2048-byte ISO have no XA subheaders.
// The signature is in the unused trailer of sector zero, outside its ISO data.
constexpr char driver2DataOnlyMarker[] = "REDRIVER2-ISO2048";
constexpr int driver2DataOnlyMarkerOffset = 2330;
