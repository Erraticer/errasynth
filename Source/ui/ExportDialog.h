#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "../ExportFile.h"
#include "UiSettings.h"

namespace osui
{
    // A file may appear between the native picker closing and delivery of
    // its asynchronous callback. Existence alone is never overwrite consent.
    template <typename Write>
    void confirmExport (juce::Component& owner, juce::File path, const char* extensions, Write write)
    {
        using errasynth::exportfile::Policy;
        if (! path.hasFileExtension (extensions) || ! path.existsAsFile())
        {
            write (Policy::createNew);
            return;
        }

        const auto id = path.getFileIdentifier();
        const auto time = path.getLastModificationTime();
        const auto size = path.getSize();
        const bool zh = UiSettings::get().factLanguage() == "zh";
        const juce::Component::SafePointer<juce::Component> safe (&owner);
        juce::AlertWindow::showAsync (
            juce::MessageBoxOptions()
                .withIconType (juce::MessageBoxIconType::QuestionIcon)
                .withTitle (zh ? juce::String::fromUTF8 ("替换已有文件？") : "Replace existing file?")
                .withMessage (path.getFullPathName())
                .withButton (zh ? juce::String::fromUTF8 ("替换") : "Replace")
                .withButton (zh ? juce::String::fromUTF8 ("取消") : "Cancel")
                .withAssociatedComponent (&owner),
            [safe, path, id, time, size, write, zh] (int answer) mutable
            {
                if (! safe || answer != 1) return;
                if (! path.existsAsFile() || path.getFileIdentifier() != id
                    || path.getLastModificationTime() != time || path.getSize() != size)
                {
                    juce::AlertWindow::showMessageBoxAsync (
                        juce::MessageBoxIconType::WarningIcon,
                        zh ? juce::String::fromUTF8 ("文件已变化") : "File changed",
                        zh ? juce::String::fromUTF8 ("未写入文件，请重新选择保存位置。")
                           : "Nothing was written. Please choose a destination again.", {}, safe.getComponent());
                    return;
                }
                write (Policy::replaceConfirmed);
            });
    }
}
