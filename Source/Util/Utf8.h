// VoltVox — UTF-8 literal helper.
// juce::String(const char*) interprets bytes as 8-bit ASCII, so any literal containing
// non-ASCII characters (…, —, ·, •, ✓, ×, −, ●) must be built from UTF-8 explicitly.
#pragma once
#include <juce_core/juce_core.h>

namespace vv
{
    inline juce::String utf8 (const char* utf8Text)
    {
        return juce::String (juce::CharPointer_UTF8 (utf8Text));
    }
}
