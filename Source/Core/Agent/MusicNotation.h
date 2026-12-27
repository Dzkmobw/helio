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

#pragma once

class TimeSignaturesSequence;
class TimeSignatureEvent;

#include "Scale.h"
#include "Temperament.h"

namespace AgentEngine
{
    struct BarBeat final
    {
        int bar = 1;      // 1-indexed
        float beat = 1.f; // 1-indexed, quarter notes (may be fractional)
    };

    struct BarRange final
    {
        int startBar = 1; // 1-indexed, inclusive
        int endBar = 1;   // 1-indexed, inclusive
    };

    struct PitchRange final
    {
        int minKey = 0;
        int maxKey = Globals::twelveToneKeyboardSize - 1;
    };

    struct TimeSignatureSegment final
    {
        float startBeat = 0.f;
        int startBar = 1;
        int numerator = Globals::Defaults::timeSignatureNumerator;
        int denominator = Globals::Defaults::timeSignatureDenominator;
        float barLengthInBeats = static_cast<float>(Globals::beatsPerBar);
    };

    class MusicNotation final
    {
    public:

        // Builds a piecewise-linear bar/beat conversion table from timeline time signatures.
        static Array<TimeSignatureSegment> buildTimeSignatureMap(
            const TimeSignaturesSequence *timeSignatures);

        static Array<TimeSignatureSegment> buildDefaultTimeSignatureMap();

        // Converts 1-indexed "bar:beat" to internal beat (0-indexed quarter notes).
        static float barBeatToBeat(const BarBeat &barBeat,
            const Array<TimeSignatureSegment> &segments);

        // Converts internal beat (0-indexed quarter notes) to 1-indexed "bar:beat".
        static BarBeat beatToBarBeat(float beat,
            const Array<TimeSignatureSegment> &segments);

        // Returns [startBeat, endBeat) for an inclusive 1-indexed bar range.
        static Range<float> barRangeToBeats(const BarRange &barRange,
            const Array<TimeSignatureSegment> &segments);

        static bool parseBarBeat(const String &text, BarBeat &outBarBeat, String &outError);
        static bool parseBarRange(const String &text, BarRange &outBarRange, String &outError);
        static String formatBarBeat(const BarBeat &barBeat);
        static String formatBeat(float beat, const Array<TimeSignatureSegment> &segments);

        // 12-TET pitch conversion (C4 == 60, matching Helio Temperament middle C).
        static bool parsePitchClass(const String &text, int &outPitchClass, String &outError);
        static bool parseNoteName(const String &text, int maxKeys, int &outMidiKey, String &outError);
        static String formatMidiKey(int midiKey);

        // Duration parsing: fraction like "1/4" (= 1 beat), "1/8" (= 0.5), "3/8" (= 1.5), "1" (= 4),
        // or numeric var (treated directly as beats). Enforces 1/16 beat grid & minNoteLength.
        static bool parseDuration(const var &value, float &outBeats, String &outError);
        static String formatDuration(float beats);

        // Grid check: value must be an integer multiple of 1/ticksPerBeat (1/16 beat).
        static bool isOnTickGrid(float beats);
        static float snapToTickGrid(float beats);

        // Scale alias mapping (major -> Ionian, minor -> Aeolian, etc.)
        static String normalizeScaleAlias(const String &name);
        static Scale::Ptr findScaleByName(const String &name,
            int periodSize, const Array<Scale::Ptr> &availableScales);
    };
}
