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

juce::Array<juce::File> favourites()
{
    juce::Array<juce::File> result;
    if (store != nullptr)
        for (const auto& path : juce::StringArray::fromLines (store->getValue ("favourites")))
            if (path.isNotEmpty())
                result.add (juce::File (path));
    return result;
}

static void saveFavourites (const juce::Array<juce::File>& list)
{
    if (store == nullptr)
        return;
    juce::StringArray paths;
    for (const auto& f : list)
        paths.add (f.getFullPathName());
    store->setValue ("favourites", paths.joinIntoString ("\n"));
}

void addFavourite (const juce::File& folder)
{
    auto list = favourites();
    if (folder.isDirectory() && ! list.contains (folder))
    {
        list.add (folder);
        saveFavourites (list);
    }
}

void removeFavourite (const juce::File& folder)
{
    auto list = favourites();
    list.removeAllInstancesOf (folder);
    saveFavourites (list);
}

} // namespace rk::AppFolders
