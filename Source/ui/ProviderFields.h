#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "UiSettings.h"

namespace osui
{
    struct ProviderRequest
    {
        juce::String address, model, key;

        bool matches (const ProviderRequest& other) const
        {
            return address == other.address && model == other.model && key == other.key;
        }

        juce::String safeError (const juce::String& message) const
        {
            return key.isNotEmpty() && message.contains (key)
                       ? juce::String ("Service error. Check the address, model and key.")
                       : message;
        }
    };

    // JUCE posts TextEditor change callbacks. A preset click, TEST, SEND or a
    // delayed key change can arrive before the pending URL change callback.
    class ProviderFields
    {
    public:
        enum class Row { chat, audio };

        ProviderFields (Row row, juce::TextEditor& url, juce::TextEditor& name,
                        juce::TextEditor& password)
            : audio (row == Row::audio), endpoint (url), model (name), key (password) {}

        void show (juce::Colour colour)
        {
            hintColour = colour;
            sync();
        }

        void sync()
        {
            auto& prefs = UiSettings::get();
            const auto& binding = audio ? prefs.genCredential() : prefs.aiCredential();
            const auto address = endpoint.getText().trim();
            const bool valid = ProviderKey::validAddress (address);
            if (address != shownAddress)
            {
                // Even empty -> empty must discard the old field's undo stack.
                key.clear();
                shownAddress = address;
            }
            else if (valid && key.getText() != shownKey)
            {
                if (audio)
                    prefs.setGenKeyFor (address, key.getText());
                else
                    prefs.setAiKeyFor (address, key.getText());
            }

            shownKey = binding.forAddress (address);
            if (key.getText() != shownKey)
                key.setText (shownKey, false);
            key.setEnabled (valid);
            const bool held = binding.heldFor (address);
            key.setTextToShowWhenEmpty (! valid ? "Enter address first"
                                        : binding.unverified() ? "Re-enter saved key"
                                        : held ? "New key if required"
                                        : "API key if required", hintColour);
            key.setTooltip (binding.unverified()
                ? "The saved key has no verified address. Enter it again if required."
                : held ? "The saved key belongs to another address. Entering a new key replaces it."
                       : "Keys are tied to the exact address. Leave blank for a keyless service.");
        }

        ProviderRequest capture()
        {
            sync();
            return { shownAddress, model.getText().trim(), shownKey.trim() };
        }

    private:
        const bool audio;
        juce::TextEditor &endpoint, &model, &key;
        juce::String shownAddress, shownKey;
        juce::Colour hintColour;
    };
}
