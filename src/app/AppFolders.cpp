// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#include "AppFolders.h"

#include <juce_data_structures/juce_data_structures.h>

namespace rk::AppFolders
{
namespace
{
juce::PropertiesFile* store = nullptr;
}

void attachSettings (juce::PropertiesFile* settings)
{
    store = settings;
}

juce::File lastFolder (const juce::String& kind, const juce::File& fallback)
{
    if (store != nullptr)
    {
        const juce::File remembered (store->getValue ("folder_" + kind));
        if (remembered.isDirectory())
            return remembered;
    }
    return fallback;
}

void setLastFolder (const juce::String& kind, const juce::File& folder)
{
    if (store != nullptr && folder.isDirectory())
        store->setValue ("folder_" + kind, folder.getFullPathName());
}

} // namespace rk::AppFolders
