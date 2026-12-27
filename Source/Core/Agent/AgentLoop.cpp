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
#include "AgentLoop.h"

namespace AgentEngine::Detail::Loop
{
    inline void emit(const AgentEventFn &fn, const AgentEvent &ev)
    {
        if (fn)
        {
            fn(ev);
        }
    }

    inline void backfillCancelledResults(Array<AgentContentBlock> &results,
        const Array<AgentContentBlock> &toolUses,
        int startIndex,
        const String &reason)
    {
        for (int j = startIndex; j < toolUses.size(); ++j)
        {
            results.add(AgentContentBlock::makeToolResult(
                toolUses.getReference(j).id, reason, true));
        }
    }
}

namespace AgentEngine
{
    AgentLoopResult AgentLoop::run(
        LlmClient &client,
        const LlmConfig &config,
        const String &systemPrompt,
        Array<AgentMessage> &messages,
        const var &toolSchemas,
        const ToolExecutorFn &executeTool,
        const AgentEventFn &emitEvent,
        std::atomic<bool> *cancelFlag,
        const AgentLoopOptions &options)
    {
        AgentLoopResult result;
        auto isCancelled = [cancelFlag]() noexcept {
            return cancelFlag != nullptr && cancelFlag->load();
        };

        auto finish = [&](LoopTerminal terminal, const String &errMsg = {}) -> AgentLoopResult
        {
            result.terminal = terminal;
            result.errorMessage = errMsg;

            AgentEvent done;
            done.type = AgentEvent::Type::Finished;
            done.terminal = terminal;
            done.text = errMsg;
            done.isError = (terminal == LoopTerminal::ModelError);
            done.inputTokens = result.totalInputTokens;
            done.outputTokens = result.totalOutputTokens;
            Detail::Loop::emit(emitEvent, done);
            return result;
        };

        while (true)
        {
            if (isCancelled())
            {
                return finish(LoopTerminal::AbortedStreaming, "cancelled by user");
            }

            if (result.turnsExecuted >= options.maxTurns)
            {
                return finish(LoopTerminal::MaxTurns,
                    "reached max turns limit (" + String(options.maxTurns) + ")");
            }

            {
                AgentEvent st;
                st.type = AgentEvent::Type::Status;
                st.text = String::fromUTF8("正在请求模型 (第 ") +
                    String(result.turnsExecuted + 1) + String::fromUTF8(" 步)...");
                Detail::Loop::emit(emitEvent, st);
            }

            const LlmResponse resp = client.sendMessage(
                config, systemPrompt, messages, toolSchemas, cancelFlag);
            result.turnsExecuted++;
            result.totalInputTokens += resp.inputTokens;
            result.totalOutputTokens += resp.outputTokens;

            if (isCancelled())
            {
                return finish(LoopTerminal::AbortedStreaming, "cancelled by user");
            }

            if (!resp.ok)
            {
                return finish(LoopTerminal::ModelError, resp.errorMessage);
            }

            // Record assistant message preserving both text and tool_use blocks.
            AgentMessage assistantMsg;
            assistantMsg.role = AgentRole::Assistant;
            if (resp.text.isNotEmpty())
            {
                assistantMsg.blocks.add(AgentContentBlock::makeText(resp.text));
                AgentEvent ev;
                ev.type = AgentEvent::Type::AssistantText;
                ev.text = resp.text;
                Detail::Loop::emit(emitEvent, ev);
            }
            for (const auto &tu : resp.toolUses)
            {
                assistantMsg.blocks.add(tu);
            }
            messages.add(std::move(assistantMsg));

            // Sole truth source: presence of tool_use blocks (never stop_reason).
            if (resp.toolUses.isEmpty())
            {
                return finish(LoopTerminal::Completed);
            }

            Array<AgentContentBlock> toolResultBlocks;
            bool abortedTools = false;
            bool hitToolLimit = false;

            for (int i = 0; i < resp.toolUses.size(); ++i)
            {
                if (isCancelled())
                {
                    Detail::Loop::backfillCancelledResults(
                        toolResultBlocks, resp.toolUses, i, "cancelled by user");
                    abortedTools = true;
                    break;
                }

                if (result.toolCallsExecuted >= options.maxToolCalls)
                {
                    Detail::Loop::backfillCancelledResults(
                        toolResultBlocks, resp.toolUses, i,
                        "skipped: max tool call limit reached");
                    hitToolLimit = true;
                    break;
                }

                const auto &tu = resp.toolUses.getReference(i);

                {
                    AgentEvent ev;
                    ev.type = AgentEvent::Type::ToolStart;
                    ev.toolId = tu.id;
                    ev.toolName = tu.toolName;
                    ev.text = JSON::toString(tu.toolInput.isObject() ? tu.toolInput : var(new DynamicObject()), true);
                    Detail::Loop::emit(emitEvent, ev);
                }

                AgentToolResult toolRes;
                if (auto *inpObj = tu.toolInput.getDynamicObject();
                    inpObj != nullptr && inpObj->hasProperty("__invalid_json__"))
                {
                    toolRes = AgentToolResult::error("invalid JSON arguments for tool '" + tu.toolName + "'");
                }
                else if (executeTool)
                {
                    toolRes = executeTool(tu.toolName, tu.toolInput);
                }
                else
                {
                    toolRes = AgentToolResult::error("no tool executor configured");
                }

                result.toolCallsExecuted++;
                if (!toolRes.isError && toolRes.changes.hasAnyChange())
                {
                    result.anyProjectChange = true;
                }

                String resultText = toolRes.summary;
                if (!toolRes.details.isVoid())
                {
                    resultText += "\n" + JSON::toString(toolRes.details, true);
                }
                toolResultBlocks.add(AgentContentBlock::makeToolResult(tu.id, resultText, toolRes.isError));

                {
                    AgentEvent ev;
                    ev.type = AgentEvent::Type::ToolEnd;
                    ev.toolId = tu.id;
                    ev.toolName = tu.toolName;
                    ev.isError = toolRes.isError;
                    ev.durationMs = toolRes.durationMs;
                    ev.text = toolRes.summary;
                    Detail::Loop::emit(emitEvent, ev);
                }
            }

            // Always append tool_result blocks so assistant tool_use never becomes orphaned.
            messages.add(AgentMessage::toolResults(std::move(toolResultBlocks)));

            if (abortedTools)
            {
                return finish(LoopTerminal::AbortedTools, "cancelled by user");
            }
            if (hitToolLimit)
            {
                return finish(LoopTerminal::MaxTurns,
                    "reached max tool calls limit (" + String(options.maxToolCalls) + ")");
            }

            // Continue -> NextTurn
        }
    }
}
