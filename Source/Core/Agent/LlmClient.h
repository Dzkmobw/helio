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

namespace AgentEngine
{
    class LlmClient
    {
    public:

        virtual ~LlmClient() = default;

        virtual LlmResponse sendMessage(const LlmConfig &config,
            const String &systemPrompt,
            const Array<AgentMessage> &messages,
            const var &toolSchemas,
            std::atomic<bool> *cancelFlag) = 0;

        virtual void cancelActiveRequest() = 0;
    };

    class OpenAICompatibleClient final : public LlmClient
    {
    public:

        OpenAICompatibleClient() = default;

        LlmResponse sendMessage(const LlmConfig &config,
            const String &systemPrompt,
            const Array<AgentMessage> &messages,
            const var &toolSchemas,
            std::atomic<bool> *cancelFlag) override;

        void cancelActiveRequest() override;

        static String buildEndpointUrl(const String &baseUrl);
        static var buildRequestBody(const LlmConfig &config,
            const String &systemPrompt,
            const Array<AgentMessage> &messages,
            const var &toolSchemas);
        static LlmResponse parseResponseBody(const String &jsonBody, int statusCode);

    private:

        CriticalSection streamLock;
        WebInputStream *activeStream = nullptr;
    };

    class AnthropicClient final : public LlmClient
    {
    public:

        AnthropicClient() = default;

        LlmResponse sendMessage(const LlmConfig &config,
            const String &systemPrompt,
            const Array<AgentMessage> &messages,
            const var &toolSchemas,
            std::atomic<bool> *cancelFlag) override;

        void cancelActiveRequest() override;

        static String buildEndpointUrl(const String &baseUrl);
        static var buildRequestBody(const LlmConfig &config,
            const String &systemPrompt,
            const Array<AgentMessage> &messages,
            const var &toolSchemas);
        static LlmResponse parseResponseBody(const String &jsonBody, int statusCode);

    private:

        CriticalSection streamLock;
        WebInputStream *activeStream = nullptr;
    };

    UniquePointer<LlmClient> createLlmClient(LlmConfig::Provider provider);
}
