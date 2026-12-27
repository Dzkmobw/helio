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
#include "ChangeRecorder.h"
#include "ContextBuilder.h"
#include "VisualDriver.h"
#include "AudioExporter.h"

namespace AgentEngine
{
    struct AgentToolResult final
    {
        bool isError = false;
        String summary;
        var details;
        double durationMs = 0.0;
        ChangeSummary changes;

        static AgentToolResult ok(String summaryText, var detailsVar = {})
        {
            AgentToolResult r;
            r.isError = false;
            r.summary = std::move(summaryText);
            r.details = std::move(detailsVar);
            return r;
        }

        static AgentToolResult error(String message, var detailsVar = {})
        {
            AgentToolResult r;
            r.isError = true;
            r.summary = std::move(message);
            r.details = std::move(detailsVar);
            return r;
        }
    };

    struct PlanItem final
    {
        String text;
        String status; // "pending", "in_progress", "done"
    };

    // Injectable confirmation gate so destructive tools don't hardcode UI dialogs.
    // Return true to proceed, false to cancel/reject.
    using ConfirmHandler = std::function<bool(const String &toolName, const String &description)>;
    using PlanUpdateHandler = std::function<void(const Array<PlanItem> &items)>;

    struct AgentEngineSettings final
    {
        bool followView = true;
        bool confirmDestructive = true;
        int deleteNotesConfirmThreshold = 64;
        float defaultNoteVelocity = 0.5f;
        AudioExportOptions audioOptions;
        File tempAudioDir;
    };

    struct AgentToolContext final
    {
        ProjectNode &project;
        AgentIdMap &idMap;
        ChangeRecorder &changeRecorder;
        VisualDriver &visualDriver;
        AgentEngineSettings &settings;
        SelectionSnapshot selectionSnapshot;
        ConfirmHandler confirmHandler;
        PlanUpdateHandler planUpdateHandler;

        bool requestConfirmation(const String &toolName, const String &description) const
        {
            if (!this->settings.confirmDestructive || !this->confirmHandler)
            {
                return true;
            }
            return this->confirmHandler(toolName, description);
        }
    };

    struct AgentTool final
    {
        enum class Kind
        {
            Read,
            Write,
            Destructive,
            Playback,
            UiOnly
        };

        String name;
        String description;
        var inputSchema;
        Kind kind = Kind::Read;
        std::function<AgentToolResult(const var &input, AgentToolContext &context)> run;
    };
}
