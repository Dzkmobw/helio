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

#include "AgentMessages.h"
#include "LlmClient.h"
#include "AgentTool.h"

namespace AgentEngine
{
    struct AgentLoopOptions final
    {
        int maxTurns = 20;
        int maxToolCalls = 200;
    };

    struct AgentLoopResult final
    {
        LoopTerminal terminal = LoopTerminal::Completed;
        String errorMessage;
        int turnsExecuted = 0;
        int toolCallsExecuted = 0;
        int totalInputTokens = 0;
        int totalOutputTokens = 0;
        bool anyProjectChange = false;
    };

    using ToolExecutorFn = std::function<AgentToolResult(const String &name, const var &input)>;
    using AgentEventFn = std::function<void(const AgentEvent &event)>;

    // Pure agent query loop distilled from Dzkmobw/claude-code (src/query.ts + src/query/transitions.ts):
    // - Explicit Continue/Terminal transitions.
    // - toolUses array is the sole truth source (never stop_reason).
    // - Backfills synthetic error tool_result blocks on abort so history stays protocol-valid.
    class AgentLoop final
    {
    public:

        static AgentLoopResult run(
            LlmClient &client,
            const LlmConfig &config,
            const String &systemPrompt,
            Array<AgentMessage> &messages,
            const var &toolSchemas,
            const ToolExecutorFn &executeTool,
            const AgentEventFn &emitEvent,
            std::atomic<bool> *cancelFlag,
            const AgentLoopOptions &options = {});
    };
}
