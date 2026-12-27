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

class ProjectNode;

#include "ChangeRecorder.h"

namespace AgentEngine
{
    // Drives existing Helio UI rolls (PianoRoll / PatternRoll) to follow engine mutations.
    // Safe no-op when disabled or when no UI layout/roll exists (e.g. headless tests).
    class VisualDriver final
    {
    public:

        bool enabled = true;

        void followChanges(ProjectNode &project, const ChangeSummary &summary) const;
        void focusRangeOnTrack(ProjectNode &project, const String &internalTrackId,
            float minBeat, float maxBeat, const Array<Note> &notesToSelect) const;
        void followPlayhead(ProjectNode &project) const;
    };
}
