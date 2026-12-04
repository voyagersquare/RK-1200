// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include <juce_data_structures/juce_data_structures.h>

namespace rk
{
/** The user's RK-1200 folder in Documents and its sub-folders. Created on start-up. */
namespace AppFolders
{
inline juce::File root()      { return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("RK-1200"); }
inline juce::File projects()  { return root().getChildFile ("Projects"); }   ///< .rk12 projects
inline juce::File sounds()    { return root().getChildFile ("Sounds"); }     ///< .rk12snd sound kits
inline juce::File sequences() { return root().getChildFile ("Sequences"); }  ///< .rk12seq sequences
inline juce::File exports()   { return root().getChildFile ("Exports"); }    ///< rendered songs, exported pads
inline juce::File samples()   { return root().getChildFile ("Samples"); }    ///< the user's own samples

inline void ensureExist()
{
    for (const auto& f : { projects(), sounds(), sequences(), exports(), samples() })
        f.createDirectory();
}

/** Remembered last folders (per kind), kept for the whole run and saved in the settings. */
juce::File lastFolder (const juce::String& kind, const juce::File& fallback);
void setLastFolder (const juce::String& kind, const juce::File& folder);
void attachSettings (juce::PropertiesFile* settings);

/** Favourite sample folders (sample browser), kept in the settings. */
juce::Array<juce::File> favourites();
void addFavourite (const juce::File& folder);
void removeFavourite (const juce::File& folder);
} // namespace AppFolders

} // namespace rk
