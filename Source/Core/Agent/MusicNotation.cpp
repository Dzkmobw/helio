/*
    This file is part of Helio music sequencer.

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program. If not, see <http://www.gnu.org/licenses/>.
*/

#include "Common.h"
#include "MusicNotation.h"
#include "TimeSignaturesSequence.h"
#include "TimeSignatureEvent.h"

namespace AgentEngine::Detail::Notation
{
    constexpr float gridEpsilon = 1e-4f;

    constexpr const char *pitchNames12[12] =
    {
        "C", "C#", "D", "Eb", "E", "F", "F#", "G", "G#", "A", "Bb", "B"
    };

    inline int letterToSemitone(juce_wchar c) noexcept
    {
        switch (CharacterFunctions::toUpperCase(c))
        {
            case 'C': return 0;
            case 'D': return 2;
            case 'E': return 4;
            case 'F': return 5;
            case 'G': return 7;
            case 'A': return 9;
            case 'B': return 11;
            default:  return -1;
        }
    }

    inline int parseAccidentals(const String &text, int startIndex, int &outEndIndex)
    {
        int offset = 0;
        int i = startIndex;
        while (i < text.length())
        {
            const auto ch = text[i];
            if (ch == '#')
            {
                offset += 1;
                ++i;
            }
            else if (ch == 'b')
            {
                offset -= 1;
                ++i;
            }
            else if (ch == 'x')
            {
                offset += 2;
                ++i;
            }
            else
            {
                break;
            }
        }
        outEndIndex = i;
        return offset;
    }

    inline String formatFloatCompact(float value)
    {
        const float rounded = std::round(value);
        if (std::abs(value - rounded) < gridEpsilon)
        {
            return String(static_cast<int>(rounded));
        }

        String s(value, 4);
        while (s.containsChar('.') && s.endsWithChar('0'))
        {
            s = s.dropLastCharacters(1);
        }
        if (s.endsWithChar('.'))
        {
            s = s.dropLastCharacters(1);
        }
        return s;
    }
}

namespace AgentEngine
{
    Array<TimeSignatureSegment> MusicNotation::buildDefaultTimeSignatureMap()
    {
        TimeSignatureSegment seg;
        seg.startBeat = 0.f;
        seg.startBar = 1;
        seg.numerator = Globals::Defaults::timeSignatureNumerator;
        seg.denominator = Globals::Defaults::timeSignatureDenominator;
        seg.barLengthInBeats = static_cast<float>(Globals::beatsPerBar);
        return { seg };
    }

    Array<TimeSignatureSegment> MusicNotation::buildTimeSignatureMap(
        const TimeSignaturesSequence *timeSignatures)
    {
        if (timeSignatures == nullptr || timeSignatures->isEmpty())
        {
            return buildDefaultTimeSignatureMap();
        }

        Array<const TimeSignatureEvent *> events;
        for (int i = 0; i < timeSignatures->size(); ++i)
        {
            if (auto *ts = dynamic_cast<TimeSignatureEvent *>(timeSignatures->getUnchecked(i)))
            {
                events.add(ts);
            }
        }

        if (events.isEmpty())
        {
            return buildDefaultTimeSignatureMap();
        }

        struct EventBeatComparator
        {
            static int compareElements(const TimeSignatureEvent *a, const TimeSignatureEvent *b) noexcept
            {
                return (a->getBeat() < b->getBeat()) ? -1 : ((a->getBeat() > b->getBeat()) ? 1 : 0);
            }
        };
        EventBeatComparator comp;
        events.sort(comp);

        Array<TimeSignatureSegment> segments;

        // Ensure bar 1 starts at beat 0 with default 4/4 if first event is after beat 0.
        if (events.getFirst()->getBeat() > Detail::Notation::gridEpsilon)
        {
            segments.add(buildDefaultTimeSignatureMap().getFirst());
        }

        for (auto *ts : events)
        {
            const float eventBeat = jmax(0.f, ts->getBeat());
            const float barLen = jmax(0.25f, ts->getBarLengthInBeats());

            int startBar = 1;
            if (!segments.isEmpty())
            {
                const auto &prev = segments.getReference(segments.size() - 1);
                if (std::abs(eventBeat - prev.startBeat) <= Detail::Notation::gridEpsilon)
                {
                    // Replace segment at the exact same beat.
                    auto &mutPrev = segments.getReference(segments.size() - 1);
                    mutPrev.numerator = ts->getNumerator();
                    mutPrev.denominator = ts->getDenominator();
                    mutPrev.barLengthInBeats = barLen;
                    continue;
                }

                const float deltaBeats = eventBeat - prev.startBeat;
                const int barsElapsed = static_cast<int>(std::ceil((deltaBeats - Detail::Notation::gridEpsilon) / prev.barLengthInBeats));
                startBar = prev.startBar + jmax(1, barsElapsed);
            }

            TimeSignatureSegment seg;
            seg.startBeat = eventBeat;
            seg.startBar = startBar;
            seg.numerator = ts->getNumerator();
            seg.denominator = ts->getDenominator();
            seg.barLengthInBeats = barLen;
            segments.add(seg);
        }

        return segments.isEmpty() ? buildDefaultTimeSignatureMap() : segments;
    }

    float MusicNotation::barBeatToBeat(const BarBeat &barBeat,
        const Array<TimeSignatureSegment> &segments)
    {
        const auto &map = segments.isEmpty() ? buildDefaultTimeSignatureMap() : segments;
        const int targetBar = jmax(1, barBeat.bar);
        const float beatOffset = barBeat.beat - 1.f;

        const TimeSignatureSegment *active = &map.getReference(0);
        for (int i = 1; i < map.size(); ++i)
        {
            if (map.getReference(i).startBar <= targetBar)
            {
                active = &map.getReference(i);
            }
            else
            {
                break;
            }
        }

        return active->startBeat +
            static_cast<float>(targetBar - active->startBar) * active->barLengthInBeats +
            beatOffset;
    }

    BarBeat MusicNotation::beatToBarBeat(float beat,
        const Array<TimeSignatureSegment> &segments)
    {
        const auto &map = segments.isEmpty() ? buildDefaultTimeSignatureMap() : segments;
        const float safeBeat = jmax(0.f, beat);

        const TimeSignatureSegment *active = &map.getReference(0);
        for (int i = 1; i < map.size(); ++i)
        {
            if (map.getReference(i).startBeat <= safeBeat + Detail::Notation::gridEpsilon)
            {
                active = &map.getReference(i);
            }
            else
            {
                break;
            }
        }

        const float rel = jmax(0.f, safeBeat - active->startBeat);
        const int barIndex = static_cast<int>(std::floor((rel + Detail::Notation::gridEpsilon) / active->barLengthInBeats));
        const float beatInBar = rel - static_cast<float>(barIndex) * active->barLengthInBeats;

        BarBeat result;
        result.bar = active->startBar + barIndex;
        result.beat = 1.f + jmax(0.f, beatInBar);
        return result;
    }

    Range<float> MusicNotation::barRangeToBeats(const BarRange &barRange,
        const Array<TimeSignatureSegment> &segments)
    {
        const float start = barBeatToBeat({ barRange.startBar, 1.f }, segments);
        const float end = barBeatToBeat({ barRange.endBar + 1, 1.f }, segments);
        return { start, jmax(start, end) };
    }

    bool MusicNotation::parseBarBeat(const String &text, BarBeat &outBarBeat, String &outError)
    {
        const auto trimmed = text.trim();
        if (trimmed.isEmpty())
        {
            outError = "position is empty (expected 'bar:beat', e.g. '1:1' or '5:2.5')";
            return false;
        }

        const int colon = trimmed.indexOfChar(':');
        if (colon <= 0 || colon == trimmed.length() - 1)
        {
            outError = "invalid position '" + trimmed + "' (expected 'bar:beat', e.g. '1:1' or '5:2.5')";
            return false;
        }

        const auto barStr = trimmed.substring(0, colon).trim();
        const auto beatStr = trimmed.substring(colon + 1).trim();

        if (!barStr.containsOnly("0123456789"))
        {
            outError = "invalid bar number in position '" + trimmed + "'";
            return false;
        }

        const int bar = barStr.getIntValue();
        if (bar < 1)
        {
            outError = "bar number must be >= 1 in position '" + trimmed + "'";
            return false;
        }

        if (!beatStr.containsOnly("0123456789."))
        {
            outError = "invalid beat value in position '" + trimmed + "'";
            return false;
        }

        const float beat = beatStr.getFloatValue();
        if (beat < 1.f)
        {
            outError = "beat value must be >= 1 in position '" + trimmed + "'";
            return false;
        }

        if (!isOnTickGrid(beat - 1.f))
        {
            outError = "beat in '" + trimmed + "' must be a multiple of 1/16 beat";
            return false;
        }

        outBarBeat = { bar, beat };
        return true;
    }

    bool MusicNotation::parseBarRange(const String &text, BarRange &outBarRange, String &outError)
    {
        const auto trimmed = text.trim();
        if (trimmed.isEmpty())
        {
            outError = "bars range is empty (expected 'N' or 'N-M', e.g. '1-8')";
            return false;
        }

        const int dash = trimmed.indexOfChar('-');
        if (dash < 0)
        {
            if (!trimmed.containsOnly("0123456789"))
            {
                outError = "invalid bars '" + trimmed + "'";
                return false;
            }
            const int bar = trimmed.getIntValue();
            if (bar < 1)
            {
                outError = "bars '" + trimmed + "': bar number must be >= 1";
                return false;
            }
            outBarRange = { bar, bar };
            return true;
        }

        const auto left = trimmed.substring(0, dash).trim();
        const auto right = trimmed.substring(dash + 1).trim();
        if (!left.containsOnly("0123456789") || !right.containsOnly("0123456789") || left.isEmpty() || right.isEmpty())
        {
            outError = "invalid bars range '" + trimmed + "' (expected 'N-M')";
            return false;
        }

        const int startBar = left.getIntValue();
        const int endBar = right.getIntValue();
        if (startBar < 1 || endBar < 1)
        {
            outError = "bars '" + trimmed + "': bar numbers must be >= 1";
            return false;
        }
        if (startBar > endBar)
        {
            outError = "bars '" + trimmed + "': start bar > end bar";
            return false;
        }

        outBarRange = { startBar, endBar };
        return true;
    }

    String MusicNotation::formatBarBeat(const BarBeat &barBeat)
    {
        return String(barBeat.bar) + ":" + Detail::Notation::formatFloatCompact(barBeat.beat);
    }

    String MusicNotation::formatBeat(float beat, const Array<TimeSignatureSegment> &segments)
    {
        return formatBarBeat(beatToBarBeat(beat, segments));
    }

    bool MusicNotation::parsePitchClass(const String &text, int &outPitchClass, String &outError)
    {
        const auto trimmed = text.trim();
        if (trimmed.isEmpty())
        {
            outError = "pitch class is empty (expected e.g. 'C', 'F#', 'Bb')";
            return false;
        }

        const int base = Detail::Notation::letterToSemitone(trimmed[0]);
        if (base < 0)
        {
            outError = "invalid pitch class '" + trimmed + "'";
            return false;
        }

        int endIdx = 1;
        const int acc = Detail::Notation::parseAccidentals(trimmed, 1, endIdx);
        if (endIdx != trimmed.length())
        {
            outError = "invalid pitch class '" + trimmed + "'";
            return false;
        }

        const int pc = ((base + acc) % 12 + 12) % 12;
        outPitchClass = pc;
        return true;
    }

    bool MusicNotation::parseNoteName(const String &text, int maxKeys, int &outMidiKey, String &outError)
    {
        const auto trimmed = text.trim();
        if (trimmed.length() < 2)
        {
            outError = "invalid note name '" + trimmed + "' (expected e.g. 'C4', 'F#3', 'Bb5')";
            return false;
        }

        const int base = Detail::Notation::letterToSemitone(trimmed[0]);
        if (base < 0)
        {
            outError = "invalid note name '" + trimmed + "'";
            return false;
        }

        int octStart = 1;
        const int acc = Detail::Notation::parseAccidentals(trimmed, 1, octStart);
        const auto octStr = trimmed.substring(octStart).trim();
        if (octStr.isEmpty() || !octStr.containsOnly("-0123456789"))
        {
            outError = "invalid octave in note name '" + trimmed + "'";
            return false;
        }

        const int octave = octStr.getIntValue();
        const int midiKey = 12 * (octave + 1) + base + acc;
        if (midiKey < 0 || midiKey >= maxKeys)
        {
            outError = "note '" + trimmed + "' (MIDI " + String(midiKey) +
                ") out of range [0, " + String(maxKeys - 1) + "]";
            return false;
        }

        outMidiKey = midiKey;
        return true;
    }

    String MusicNotation::formatMidiKey(int midiKey)
    {
        const int safeKey = jmax(0, midiKey);
        const int pc = safeKey % 12;
        const int octave = (safeKey / 12) - 1;
        return String(Detail::Notation::pitchNames12[pc]) + String(octave);
    }

    bool MusicNotation::parseDuration(const var &value, float &outBeats, String &outError)
    {
        float beats = 0.f;

        if (value.isInt() || value.isInt64() || value.isDouble())
        {
            beats = static_cast<float>(static_cast<double>(value));
        }
        else if (value.isString())
        {
            const auto str = value.toString().trim();
            if (str.isEmpty())
            {
                outError = "duration is empty";
                return false;
            }

            const int slash = str.indexOfChar('/');
            if (slash > 0)
            {
                const auto numStr = str.substring(0, slash).trim();
                const auto denStr = str.substring(slash + 1).trim();
                if (!numStr.containsOnly("0123456789") || !denStr.containsOnly("0123456789") ||
                    numStr.isEmpty() || denStr.isEmpty())
                {
                    outError = "invalid duration fraction '" + str + "'";
                    return false;
                }
                const float num = numStr.getFloatValue();
                const float den = denStr.getFloatValue();
                if (den <= 0.f)
                {
                    outError = "duration denominator must be > 0 in '" + str + "'";
                    return false;
                }
                // Whole note (1) == 4 beats, quarter note (1/4) == 1 beat.
                beats = (num / den) * static_cast<float>(Globals::beatsPerBar);
            }
            else if (str == "1")
            {
                // Fraction shorthand: "1" means whole note (4 beats).
                beats = static_cast<float>(Globals::beatsPerBar);
            }
            else if (str.containsOnly("0123456789."))
            {
                beats = str.getFloatValue();
            }
            else
            {
                outError = "invalid duration '" + str + "' (expected e.g. '1/4', '1/8', '3/8', or beats number)";
                return false;
            }
        }
        else
        {
            outError = "duration must be a fraction string or number";
            return false;
        }

        if (beats < Globals::minNoteLength - Detail::Notation::gridEpsilon)
        {
            outError = "duration must be >= 1/16 beat (" + String(Globals::minNoteLength) + ")";
            return false;
        }

        if (!isOnTickGrid(beats))
        {
            outError = "duration (" + Detail::Notation::formatFloatCompact(beats) +
                " beats) must be a multiple of 1/16 beat";
            return false;
        }

        outBeats = snapToTickGrid(beats);
        return true;
    }

    String MusicNotation::formatDuration(float beats)
    {
        const int ticks = static_cast<int>(std::round(beats * static_cast<float>(Globals::ticksPerBeat)));
        const int wholeTicks = Globals::beatsPerBar * Globals::ticksPerBeat; // 64 ticks
        if (ticks <= 0)
        {
            return "0";
        }
        if (ticks % wholeTicks == 0)
        {
            return String(ticks / wholeTicks);
        }

        // Reduce fraction ticks / 64.
        int num = ticks;
        int den = wholeTicks;
        while ((num % 2 == 0) && (den % 2 == 0))
        {
            num /= 2;
            den /= 2;
        }
        return String(num) + "/" + String(den);
    }

    bool MusicNotation::isOnTickGrid(float beats)
    {
        const float ticks = beats * static_cast<float>(Globals::ticksPerBeat);
        return std::abs(ticks - std::round(ticks)) <= Detail::Notation::gridEpsilon * Globals::ticksPerBeat;
    }

    float MusicNotation::snapToTickGrid(float beats)
    {
        return roundBeat(beats);
    }

    String MusicNotation::normalizeScaleAlias(const String &name)
    {
        const auto lower = name.trim().toLowerCase();
        if (lower == "major" || lower == "maj")                   return "Ionian";
        if (lower == "minor" || lower == "min" ||
            lower == "natural minor")                             return "Aeolian";
        if (lower == "harmonic minor")                            return "Harmonic Minor";
        if (lower == "melodic minor")                             return "Melodic Minor";
        if (lower == "dorian")                                    return "Dorian";
        if (lower == "phrygian")                                  return "Phrygian";
        if (lower == "lydian")                                    return "Lydian";
        if (lower == "mixolydian")                                return "Mixolydian";
        if (lower == "locrian")                                   return "Locrian";
        return name.trim();
    }

    Scale::Ptr MusicNotation::findScaleByName(const String &name,
        int periodSize, const Array<Scale::Ptr> &availableScales)
    {
        const auto target = normalizeScaleAlias(name);
        for (const auto &scale : availableScales)
        {
            if (scale != nullptr &&
                scale->getBasePeriod() == periodSize &&
                scale->getUnlocalizedName().equalsIgnoreCase(target))
            {
                return scale;
            }
        }
        return nullptr;
    }
}
