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

#include "AgentIdMap.h"
#include "MusicNotation.h"

namespace AgentEngine
{
    struct SelectionSnapshot final
    {
        bool hasSelection = false;
        String trackShortId;
        String trackName;
        String internalTrackId;
        Array<MidiEvent::Id> noteIds;
        StringArray noteShortIds;
        float minBeat = 0.f;
        float maxBeat = 0.f;
        int minKey = 0;
        int maxKey = 0;
    };

    class ContextBuilder final
    {
    public:

        static Array<TimeSignatureSegment> getTimeSignatureMap(const ProjectNode &project);
        static SelectionSnapshot captureSelection(ProjectNode &project, AgentIdMap &idMap);

        // Builds the concise multi-line [Helio 状态] block for model context.
        static String buildStatusHeader(ProjectNode &project, AgentIdMap &idMap,
            const SelectionSnapshot *selection = nullptr);

        // Builds structured data for the `get_project` tool.
        static var buildProjectDetails(ProjectNode &project, AgentIdMap &idMap,
            const SelectionSnapshot *selection = nullptr);

        // Helper to read effective project tempo BPM (first point on tempo track, or 120).
        static int getPrimaryTempoBpm(const ProjectNode &project);

        // Finds the currently active project from Workspace tree (or nullptr if headless/none).
        static ProjectNode *findActiveProject();
    };
}
