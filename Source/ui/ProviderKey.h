#pragma once
#include <juce_core/juce_core.h>

namespace osui
{
    // One slot per connection row, not a keyring. Only an explicit edit of
    // the key changes its owner. Model, preset label and URL edits never do.
    class ProviderKey
    {
    public:
        static juce::String hostFor (const juce::String& address)
        {
            const auto s = address.trim();
            if ((! s.startsWithIgnoreCase ("https://") && ! s.startsWithIgnoreCase ("http://"))
                || s.containsAnyOf (" \t\r\n\\#"))
                return {};

            const auto authority = s.fromFirstOccurrenceOf ("://", false, false)
                                    .upToFirstOccurrenceOf ("/", false, false)
                                    .upToFirstOccurrenceOf ("?", false, false);
            if (authority.isEmpty() || authority.containsChar ('@'))
                return {};

            const bool v6 = authority.startsWithChar ('[');
            const auto host = v6 ? authority.upToFirstOccurrenceOf ("]", true, false)
                                 : authority.upToFirstOccurrenceOf (":", false, false);
            if (host.isEmpty() || (v6 ? (! host.endsWithChar (']') || ! host.containsChar (':'))
                                      : host.containsAnyOf ("[]")))
                return {};
            if (host == authority)
                return host;
            const auto port = authority.substring (host.length() + 1);
            if (authority[host.length()] != ':' || port.isEmpty() || port.length() > 5
                || ! port.containsOnly ("0123456789") || port.getIntValue() < 1
                || port.getIntValue() > 65535)
                return {};
            return host;
        }

        static bool validAddress (const juce::String& address)
        {
            return hostFor (address).isNotEmpty();
        }

        juce::String forAddress (const juce::String& address) const
        {
            return owner.isNotEmpty() && owner == address.trim() ? secret : juce::String();
        }

        bool unverified() const { return owner.isEmpty() && secret.isNotEmpty(); }

        bool heldFor (const juce::String& address) const
        {
            return secret.isNotEmpty() && forAddress (address).isEmpty();
        }

        bool edit (const juce::String& address, const juce::String& value)
        {
            if (! validAddress (address) || value.containsAnyOf ("\r\n")
                || forAddress (address) == value)
                return false;
            secret = value;
            owner = value.isEmpty() ? juce::String() : address.trim();
            return true;
        }

        void load (const juce::DynamicObject& obj, const juce::String& field)
        {
            secret = obj.getProperty (field).toString();
            if (secret.isEmpty())
                secret = obj.getProperty (field + "Held").toString();
            const auto address = obj.getProperty (field + "Endpoint").toString();
            // Older files do not prove where a key came from. Keep it dormant
            // until the user explicitly enters a key for a valid destination.
            owner = validAddress (address) && ! secret.containsAnyOf ("\r\n")
                        ? address.trim() : juce::String();
        }

        void save (juce::DynamicObject& obj, const juce::String& field,
                   const juce::String& address) const
        {
            // Never leave an inactive secret in the legacy active field.
            obj.setProperty (field, forAddress (address));
            if (heldFor (address))
                obj.setProperty (field + "Held", secret);
            if (owner.isNotEmpty())
                obj.setProperty (field + "Endpoint", owner);
        }

    private:
        juce::String owner, secret;
    };
}
