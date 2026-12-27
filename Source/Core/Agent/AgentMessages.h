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

namespace AgentEngine
{
    enum class AgentRole
    {
        User,
        Assistant
    };

    struct AgentContentBlock final
    {
        enum class Type
        {
            Text,
            ToolUse,
            ToolResult
        };

        Type type = Type::Text;
        String text;
        String id;        // tool_use id or tool_use_id for ToolResult
        String toolName;  // for ToolUse
        var toolInput;    // JSON object for ToolUse
        bool isError = false;

        static AgentContentBlock makeText(String t)
        {
            AgentContentBlock b;
            b.type = Type::Text;
            b.text = std::move(t);
            return b;
        }

        static AgentContentBlock makeToolUse(String callId, String name, var input)
        {
            AgentContentBlock b;
            b.type = Type::ToolUse;
            b.id = std::move(callId);
            b.toolName = std::move(name);
            b.toolInput = std::move(input);
            return b;
        }

        static AgentContentBlock makeToolResult(String callId, String content, bool err = false)
        {
            AgentContentBlock b;
            b.type = Type::ToolResult;
            b.id = std::move(callId);
            b.text = std::move(content);
            b.isError = err;
            return b;
        }
    };

    struct AgentMessage final
    {
        AgentRole role = AgentRole::User;
        Array<AgentContentBlock> blocks;

        static AgentMessage userText(String text)
        {
            AgentMessage m;
            m.role = AgentRole::User;
            m.blocks.add(AgentContentBlock::makeText(std::move(text)));
            return m;
        }

        static AgentMessage toolResults(Array<AgentContentBlock> results)
        {
            AgentMessage m;
            m.role = AgentRole::User;
            m.blocks = std::move(results);
            return m;
        }
    };

    // Explicit loop transitions distilled from Dzkmobw/claude-code src/query/transitions.ts
    enum class LoopContinue
    {
        NextTurn
    };

    enum class LoopTerminal
    {
        Completed,
        MaxTurns,
        AbortedStreaming,
        AbortedTools,
        ModelError
    };

    inline String loopTerminalToString(LoopTerminal t)
    {
        switch (t)
        {
            case LoopTerminal::Completed:        return "completed";
            case LoopTerminal::MaxTurns:         return "max_turns";
            case LoopTerminal::AbortedStreaming: return "aborted_streaming";
            case LoopTerminal::AbortedTools:     return "aborted_tools";
            case LoopTerminal::ModelError:       return "model_error";
            default:                             return "unknown";
        }
    }

    struct LlmConfig final
    {
        enum class Provider
        {
            OpenAICompatible,
            Anthropic
        };

        Provider provider = Provider::OpenAICompatible;
        String baseUrl = "https://api.openai.com";
        String apiKey;
        String model;
        int maxTokens = 8192;
        int timeoutMs = 60000;

        static String defaultBaseUrlFor(Provider p)
        {
            return (p == Provider::Anthropic) ? "https://api.anthropic.com" : "https://api.openai.com";
        }

        static LlmConfig loadFromEnvironment()
        {
            LlmConfig cfg;
            const String prov = SystemStats::getEnvironmentVariable("HELIO_AGENT_PROVIDER", "").trim().toLowerCase();
            if (prov == "anthropic" || prov == "claude")
            {
                cfg.provider = Provider::Anthropic;
            }
            else
            {
                cfg.provider = Provider::OpenAICompatible;
            }
            cfg.baseUrl = SystemStats::getEnvironmentVariable("HELIO_AGENT_BASE_URL", defaultBaseUrlFor(cfg.provider)).trim();
            if (cfg.baseUrl.isEmpty())
            {
                cfg.baseUrl = defaultBaseUrlFor(cfg.provider);
            }
            cfg.apiKey = SystemStats::getEnvironmentVariable("HELIO_AGENT_API_KEY", "").trim();
            cfg.model = SystemStats::getEnvironmentVariable("HELIO_AGENT_MODEL", "").trim();
            return cfg;
        }
    };

    struct LlmResponse final
    {
        bool ok = false;
        int statusCode = 0;
        String errorMessage;
        String text;
        Array<AgentContentBlock> toolUses; // Sole truth source for continuing the loop
        int inputTokens = 0;
        int outputTokens = 0;
    };

    struct AgentEvent final
    {
        enum class Type
        {
            Status,
            AssistantText,
            ToolStart,
            ToolEnd,
            Finished
        };

        Type type = Type::Status;
        String text;
        String toolId;
        String toolName;
        bool isError = false;
        double durationMs = 0.0;
        int inputTokens = 0;
        int outputTokens = 0;
        LoopTerminal terminal = LoopTerminal::Completed;
    };
}
