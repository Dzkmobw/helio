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

#include "AgentMessages.h"
#include "AgentLoop.h"
#include "ToolRegistry.h"
#include "TurnManager.h"

namespace AgentEngine
{
    // Minimal QueryEngine-style runner owning the background thread, conversation state,
    // TurnManager transaction boundary, and message-thread tool dispatching.
    class AgentRunner final : private Thread
    {
    public:

        AgentRunner();
        ~AgentRunner() override;

        LlmConfig &getConfig() noexcept { return this->config; }
        const LlmConfig &getConfig() const noexcept { return this->config; }
        void setConfig(LlmConfig newConfig);

        AgentEngineSettings &getSettings() noexcept { return this->settings; }
        const AgentEngineSettings &getSettings() const noexcept { return this->settings; }

        void setEventCallback(AgentEventFn callback);
        void setConfirmHandler(ConfirmHandler handler);

        bool isRunning() const noexcept { return this->running.load(); }

        // Starts a turn against the given project (called on the message thread).
        bool submit(ProjectNode &project, const String &userPrompt, String &outError);
        void stop();
        void reset();

        bool canUndoLastTurn(const ProjectNode &project) const;
        bool undoLastTurn(ProjectNode &project);

        const ToolRegistry &getToolRegistry() const noexcept { return this->registry; }
        static String getDefaultSystemPrompt();

    private:

        void run() override;
        AgentToolResult dispatchToolToMessageThread(const String &name, const var &input);
        void emitOnMessageThread(AgentEvent event);

        ToolRegistry registry;
        AgentIdMap idMap;
        ChangeRecorder changeRecorder;
        VisualDriver visualDriver;
        TurnManager turnManager;
        AgentEngineSettings settings;
        LlmConfig config;

        Array<AgentMessage> messages;
        String systemPrompt;

        WeakReference<TreeNode> activeProject;
        SelectionSnapshot activeSelection;

        CriticalSection clientLock;
        UniquePointer<LlmClient> activeClient;

        std::atomic<bool> running { false };
        std::atomic<bool> cancelFlag { false };

        AgentEventFn eventCallback;
        ConfirmHandler confirmHandler;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AgentRunner)
    };
}
