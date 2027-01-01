#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <string_view>

namespace daw::ui {

// Session DAW Visual Design Bible, sections 2–5.
inline const juce::Colour background{0xff16181d}, panel{0xff1e2127}, raised{0xff262a32},
    control{0xff2f343e}, line{0xff323741}, strongLine{0xff434a57},
    ink{0xffe6e8ec}, muted{0xff9ca3af}, disabled{0xff6b7280},
    accent{0xff20b2aa}, focus{0xff2dd4bf}, play{0xff22c55e}, record{0xffef4444}, amber{0xfff59e0b},
    paper{0xfff6f3ec}, scoreInk{0xff1a1a1a};
inline const juce::Colour woodwinds{0xff34a874}, brass{0xffd4a13b}, percussion{0xff8b63c9},
    keyboards{0xff2ba6a4}, strings{0xff4a8ad4}, cellos{0xffd47a4a}, basses{0xffc85252};

inline constexpr float controlRadius = 4.0f;
inline constexpr float panelRadius = 6.0f;
inline constexpr float familyFill = 0.22f;
inline constexpr int trackHeaderWidth = 224;
inline constexpr int inspectorWidth = 264;

inline juce::Colour familyColour(std::string_view section)
{
    if (section == "Woodwinds") return woodwinds;
    if (section == "Brass") return brass;
    if (section == "Percussion") return percussion;
    if (section == "Keyboards / Harp") return keyboards;
    if (section == "Strings") return strings;
    return muted;
}

inline juce::Font font(float size, bool bold = false)
{
    return juce::Font(juce::FontOptions(size, bold ? juce::Font::bold : juce::Font::plain));
}

inline juce::Font readoutFont(float size)
{
    return juce::Font(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), size, juce::Font::plain));
}

} // namespace daw::ui
