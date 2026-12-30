#pragma once
#include <juce_core/juce_core.h>

namespace osui::presetSave
{
    inline juce::String suffix (int choice)
    {
        switch (choice)
        {
            case 2: return ".errasynth";
            case 1: return ".vital";
            case 3: return ".fxp";
            default: return {};
        }
    }

    inline bool known (const juce::String& name)
    {
        return name.endsWithIgnoreCase (".errasynth") || name.endsWithIgnoreCase (".vital")
            || name.endsWithIgnoreCase (".fxp");
    }

    inline juce::String suggestion (juce::String name, const juce::String& extension)
    {
        name = juce::File::createLegalFileName (name).trim();
        if (known (name))
            name = name.upToLastOccurrenceOf (".", false, false);
        return (name.isEmpty() || name == "Init" ? juce::String ("patch") : name) + extension;
    }

    struct Target
    {
        juce::File file;
        bool requireNew;

        juce::String problem() const
        {
            if (file.isDirectory() || file.isSymbolicLink() || (requireNew && file.exists()))
                return "Choose a new preset name. Cannot save to " + file.getFileName() + ".";
            return {};
        }
    };

    // Only the exact chooser result was covered by its overwrite prompt.
    inline Target resolve (const juce::File& picked, const juce::String& extension)
    {
        const auto name = picked.getFileName();
        if (extension.isEmpty() || name.trim().isEmpty())
            return { {}, true };

        if (known (name))
        {
            if (! name.endsWithIgnoreCase (extension) || name.dropLastCharacters (extension.length()).trim().isEmpty())
                return { {}, true };

            // savePreset canonicalises .VITAL to .vital even on case-sensitive volumes.
            if (extension == ".vital" && ! name.endsWith (extension))
                return { picked.withFileExtension (extension), true };

            return { picked, ! picked.exists() };
        }

        // A dot may be part of a title ("Cloud v1.2"). Never strip it.
        return { picked.getSiblingFile (name + extension), true };
    }
}
