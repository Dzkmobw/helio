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
#include "LlmClient.h"

namespace AgentEngine::Detail::Http
{
    inline String trimTrailingSlash(String url)
    {
        url = url.trim();
        while (url.endsWithChar('/'))
        {
            url = url.dropLastCharacters(1);
        }
        return url;
    }

    inline String postJson(const String &endpoint,
        const String &extraHeaders,
        const String &jsonBody,
        int timeoutMs,
        std::atomic<bool> *cancelFlag,
        CriticalSection &streamLock,
        WebInputStream *&activeStreamPtr,
        int &outStatusCode,
        String &outError)
    {
        outStatusCode = 0;

        if (cancelFlag != nullptr && cancelFlag->load())
        {
            outError = "cancelled";
            return {};
        }

        const URL url = URL(endpoint).withPOSTData(jsonBody);
        StringPairArray responseHeaders;
        auto options = URL::InputStreamOptions(URL::ParameterHandling::inPostData)
            .withExtraHeaders(extraHeaders)
            .withConnectionTimeoutMs(timeoutMs)
            .withResponseHeaders(&responseHeaders)
            .withStatusCode(&outStatusCode)
            .withNumRedirectsToFollow(5);

        std::unique_ptr<InputStream> rawStream(url.createInputStream(options));
        if (rawStream == nullptr)
        {
            outError = "failed to open HTTP connection to " + endpoint;
            return {};
        }

        auto *webStream = dynamic_cast<WebInputStream *>(rawStream.get());
        {
            const ScopedLock lock(streamLock);
            activeStreamPtr = webStream;
        }

        MemoryBlock responseBytes;
        char buffer[4096];
        while (!rawStream->isExhausted())
        {
            if (cancelFlag != nullptr && cancelFlag->load())
            {
                if (webStream != nullptr)
                {
                    webStream->cancel();
                }
                {
                    const ScopedLock lock(streamLock);
                    activeStreamPtr = nullptr;
                }
                outError = "cancelled";
                return {};
            }

            const int bytesRead = rawStream->read(buffer, sizeof(buffer));
            if (bytesRead <= 0)
            {
                break;
            }
            responseBytes.append(buffer, static_cast<size_t>(bytesRead));
        }

        {
            const ScopedLock lock(streamLock);
            activeStreamPtr = nullptr;
        }

        return String::fromUTF8(static_cast<const char *>(responseBytes.getData()),
            static_cast<int>(responseBytes.getSize()));
    }

    inline String extractErrorMessage(const var &parsed, const String &fallbackBody, int statusCode)
    {
        if (auto *root = parsed.getDynamicObject())
        {
            const auto errProp = root->getProperty("error");
            if (auto *errObj = errProp.getDynamicObject())
            {
                const String msg = errObj->getProperty("message").toString();
                if (msg.isNotEmpty()) return "HTTP " + String(statusCode) + ": " + msg;
            }
            else if (errProp.isString() && errProp.toString().isNotEmpty())
            {
                return "HTTP " + String(statusCode) + ": " + errProp.toString();
            }
            const String topMsg = root->getProperty("message").toString();
            if (topMsg.isNotEmpty()) return "HTTP " + String(statusCode) + ": " + topMsg;
        }
        return "HTTP " + String(statusCode) + (fallbackBody.isNotEmpty() ? (": " + fallbackBody.substring(0, 300)) : String());
    }
}

namespace AgentEngine
{
    //===------------------------------------------------------------------===//
    // OpenAICompatibleClient
    //===------------------------------------------------------------------===//

    String OpenAICompatibleClient::buildEndpointUrl(const String &baseUrl)
    {
        const String clean = Detail::Http::trimTrailingSlash(baseUrl);
        if (clean.endsWithIgnoreCase("/chat/completions"))
        {
            return clean;
        }
        if (clean.endsWithIgnoreCase("/v1"))
        {
            return clean + "/chat/completions";
        }
        return clean + "/v1/chat/completions";
    }

    var OpenAICompatibleClient::buildRequestBody(const LlmConfig &config,
        const String &systemPrompt,
        const Array<AgentMessage> &messages,
        const var &toolSchemas)
    {
        auto *body = new DynamicObject();
        body->setProperty("model", config.model);
        body->setProperty("max_tokens", config.maxTokens);
        body->setProperty("stream", false);

        Array<var> msgArr;
        if (systemPrompt.isNotEmpty())
        {
            auto *sys = new DynamicObject();
            sys->setProperty("role", "system");
            sys->setProperty("content", systemPrompt);
            msgArr.add(var(sys));
        }

        for (const auto &msg : messages)
        {
            if (msg.role == AgentRole::User)
            {
                StringArray texts;
                for (const auto &b : msg.blocks)
                {
                    if (b.type == AgentContentBlock::Type::ToolResult)
                    {
                        auto *toolMsg = new DynamicObject();
                        toolMsg->setProperty("role", "tool");
                        toolMsg->setProperty("tool_call_id", b.id);
                        toolMsg->setProperty("content", b.text);
                        msgArr.add(var(toolMsg));
                    }
                    else if (b.type == AgentContentBlock::Type::Text && b.text.isNotEmpty())
                    {
                        texts.add(b.text);
                    }
                }
                if (!texts.isEmpty())
                {
                    auto *uMsg = new DynamicObject();
                    uMsg->setProperty("role", "user");
                    uMsg->setProperty("content", texts.joinIntoString("\n"));
                    msgArr.add(var(uMsg));
                }
            }
            else
            {
                auto *aMsg = new DynamicObject();
                aMsg->setProperty("role", "assistant");
                StringArray texts;
                Array<var> toolCalls;

                for (const auto &b : msg.blocks)
                {
                    if (b.type == AgentContentBlock::Type::Text && b.text.isNotEmpty())
                    {
                        texts.add(b.text);
                    }
                    else if (b.type == AgentContentBlock::Type::ToolUse)
                    {
                        auto *tc = new DynamicObject();
                        tc->setProperty("id", b.id);
                        tc->setProperty("type", "function");
                        auto *fn = new DynamicObject();
                        fn->setProperty("name", b.toolName);
                        const var argObj = b.toolInput.isObject() ? b.toolInput : var(new DynamicObject());
                        fn->setProperty("arguments", JSON::toString(argObj, true));
                        tc->setProperty("function", var(fn));
                        toolCalls.add(var(tc));
                    }
                }

                if (!texts.isEmpty())
                {
                    aMsg->setProperty("content", texts.joinIntoString("\n"));
                }
                else
                {
                    aMsg->setProperty("content", var());
                }

                if (!toolCalls.isEmpty())
                {
                    aMsg->setProperty("tool_calls", toolCalls);
                }

                msgArr.add(var(aMsg));
            }
        }
        body->setProperty("messages", msgArr);

        if (const auto *schemasArr = toolSchemas.getArray())
        {
            if (!schemasArr->isEmpty())
            {
                Array<var> toolsOut;
                for (const auto &entry : *schemasArr)
                {
                    if (auto *so = entry.getDynamicObject())
                    {
                        auto *t = new DynamicObject();
                        t->setProperty("type", "function");
                        auto *fn = new DynamicObject();
                        fn->setProperty("name", so->getProperty("name"));
                        fn->setProperty("description", so->getProperty("description"));
                        fn->setProperty("parameters", so->getProperty("input_schema"));
                        t->setProperty("function", var(fn));
                        toolsOut.add(var(t));
                    }
                }
                body->setProperty("tools", toolsOut);
            }
        }

        return var(body);
    }

    LlmResponse OpenAICompatibleClient::parseResponseBody(const String &jsonBody, int statusCode)
    {
        LlmResponse res;
        res.statusCode = statusCode;

        var parsed;
        const auto parseErr = JSON::parse(jsonBody, parsed);
        if (statusCode < 200 || statusCode >= 300)
        {
            res.errorMessage = Detail::Http::extractErrorMessage(parsed, jsonBody, statusCode);
            return res;
        }
        if (parseErr.failed() || !parsed.isObject())
        {
            res.errorMessage = "failed to parse OpenAI response JSON: " + parseErr.getErrorMessage();
            return res;
        }

        auto *root = parsed.getDynamicObject();
        if (auto *usage = root->getProperty("usage").getDynamicObject())
        {
            res.inputTokens = static_cast<int>(usage->getProperty("prompt_tokens"));
            res.outputTokens = static_cast<int>(usage->getProperty("completion_tokens"));
        }

        const auto *choices = root->getProperty("choices").getArray();
        if (choices == nullptr || choices->isEmpty())
        {
            res.errorMessage = "OpenAI response contains no choices";
            return res;
        }

        auto *msgObj = choices->getReference(0).getDynamicObject() != nullptr
            ? choices->getReference(0).getDynamicObject()->getProperty("message").getDynamicObject()
            : nullptr;
        if (msgObj == nullptr)
        {
            res.errorMessage = "OpenAI response choice has no message object";
            return res;
        }

        const auto contentVar = msgObj->getProperty("content");
        if (contentVar.isString())
        {
            res.text = contentVar.toString();
        }

        if (const auto *toolCalls = msgObj->getProperty("tool_calls").getArray())
        {
            for (const auto &tcVar : *toolCalls)
            {
                auto *tcObj = tcVar.getDynamicObject();
                if (tcObj == nullptr) continue;
                auto *fnObj = tcObj->getProperty("function").getDynamicObject();
                if (fnObj == nullptr) continue;

                const String id = tcObj->getProperty("id").toString();
                const String name = fnObj->getProperty("name").toString();
                const String argsStr = fnObj->getProperty("arguments").toString();

                var argsVar(new DynamicObject());
                if (argsStr.trim().isNotEmpty())
                {
                    var tmp;
                    if (JSON::parse(argsStr, tmp).wasOk() && tmp.isObject())
                    {
                        argsVar = tmp;
                    }
                    else
                    {
                        auto *bad = new DynamicObject();
                        bad->setProperty("__invalid_json__", argsStr);
                        argsVar = var(bad);
                    }
                }
                res.toolUses.add(AgentContentBlock::makeToolUse(id, name, argsVar));
            }
        }

        res.ok = true;
        return res;
    }

    LlmResponse OpenAICompatibleClient::sendMessage(const LlmConfig &config,
        const String &systemPrompt,
        const Array<AgentMessage> &messages,
        const var &toolSchemas,
        std::atomic<bool> *cancelFlag)
    {
        const String endpoint = buildEndpointUrl(config.baseUrl);
        const String payload = JSON::toString(buildRequestBody(config, systemPrompt, messages, toolSchemas), true);

        String headers = "Content-Type: application/json\r\n";
        if (config.apiKey.isNotEmpty())
        {
            headers += "Authorization: Bearer " + config.apiKey + "\r\n";
        }

        int statusCode = 0;
        String err;
        const String respBody = Detail::Http::postJson(endpoint, headers, payload,
            config.timeoutMs, cancelFlag, this->streamLock, this->activeStream, statusCode, err);

        if (err.isNotEmpty())
        {
            LlmResponse res;
            res.statusCode = statusCode;
            res.errorMessage = err;
            return res;
        }
        return parseResponseBody(respBody, statusCode);
    }

    void OpenAICompatibleClient::cancelActiveRequest()
    {
        const ScopedLock lock(this->streamLock);
        if (this->activeStream != nullptr)
        {
            this->activeStream->cancel();
        }
    }

    //===------------------------------------------------------------------===//
    // AnthropicClient
    //===------------------------------------------------------------------===//

    String AnthropicClient::buildEndpointUrl(const String &baseUrl)
    {
        const String clean = Detail::Http::trimTrailingSlash(baseUrl);
        if (clean.endsWithIgnoreCase("/v1/messages"))
        {
            return clean;
        }
        if (clean.endsWithIgnoreCase("/v1"))
        {
            return clean + "/messages";
        }
        return clean + "/v1/messages";
    }

    var AnthropicClient::buildRequestBody(const LlmConfig &config,
        const String &systemPrompt,
        const Array<AgentMessage> &messages,
        const var &toolSchemas)
    {
        auto *body = new DynamicObject();
        body->setProperty("model", config.model);
        body->setProperty("max_tokens", config.maxTokens);
        body->setProperty("stream", false);

        if (systemPrompt.isNotEmpty())
        {
            body->setProperty("system", systemPrompt);
        }

        Array<var> msgArr;
        for (const auto &msg : messages)
        {
            auto *mObj = new DynamicObject();
            mObj->setProperty("role", msg.role == AgentRole::Assistant ? "assistant" : "user");
            Array<var> contentBlocks;

            for (const auto &b : msg.blocks)
            {
                if (b.type == AgentContentBlock::Type::Text)
                {
                    if (b.text.isNotEmpty())
                    {
                        auto *cb = new DynamicObject();
                        cb->setProperty("type", "text");
                        cb->setProperty("text", b.text);
                        contentBlocks.add(var(cb));
                    }
                }
                else if (b.type == AgentContentBlock::Type::ToolUse)
                {
                    auto *cb = new DynamicObject();
                    cb->setProperty("type", "tool_use");
                    cb->setProperty("id", b.id);
                    cb->setProperty("name", b.toolName);
                    cb->setProperty("input", b.toolInput.isObject() ? b.toolInput : var(new DynamicObject()));
                    contentBlocks.add(var(cb));
                }
                else if (b.type == AgentContentBlock::Type::ToolResult)
                {
                    auto *cb = new DynamicObject();
                    cb->setProperty("type", "tool_result");
                    cb->setProperty("tool_use_id", b.id);
                    cb->setProperty("content", b.text);
                    if (b.isError)
                    {
                        cb->setProperty("is_error", true);
                    }
                    contentBlocks.add(var(cb));
                }
            }

            mObj->setProperty("content", contentBlocks);
            msgArr.add(var(mObj));
        }
        body->setProperty("messages", msgArr);

        if (const auto *schemasArr = toolSchemas.getArray())
        {
            if (!schemasArr->isEmpty())
            {
                body->setProperty("tools", toolSchemas);
            }
        }

        return var(body);
    }

    LlmResponse AnthropicClient::parseResponseBody(const String &jsonBody, int statusCode)
    {
        LlmResponse res;
        res.statusCode = statusCode;

        var parsed;
        const auto parseErr = JSON::parse(jsonBody, parsed);
        if (statusCode < 200 || statusCode >= 300)
        {
            res.errorMessage = Detail::Http::extractErrorMessage(parsed, jsonBody, statusCode);
            return res;
        }
        if (parseErr.failed() || !parsed.isObject())
        {
            res.errorMessage = "failed to parse Anthropic response JSON: " + parseErr.getErrorMessage();
            return res;
        }

        auto *root = parsed.getDynamicObject();
        if (auto *usage = root->getProperty("usage").getDynamicObject())
        {
            res.inputTokens = static_cast<int>(usage->getProperty("input_tokens"));
            res.outputTokens = static_cast<int>(usage->getProperty("output_tokens"));
        }

        StringArray texts;
        if (const auto *contentArr = root->getProperty("content").getArray())
        {
            for (const auto &cbVar : *contentArr)
            {
                auto *cb = cbVar.getDynamicObject();
                if (cb == nullptr) continue;
                const String type = cb->getProperty("type").toString();
                if (type == "text")
                {
                    const String t = cb->getProperty("text").toString();
                    if (t.isNotEmpty()) texts.add(t);
                }
                else if (type == "tool_use")
                {
                    const String id = cb->getProperty("id").toString();
                    const String name = cb->getProperty("name").toString();
                    const var inputVar = cb->getProperty("input").isObject()
                        ? cb->getProperty("input") : var(new DynamicObject());
                    res.toolUses.add(AgentContentBlock::makeToolUse(id, name, inputVar));
                }
            }
        }
        res.text = texts.joinIntoString("\n");
        res.ok = true;
        return res;
    }

    LlmResponse AnthropicClient::sendMessage(const LlmConfig &config,
        const String &systemPrompt,
        const Array<AgentMessage> &messages,
        const var &toolSchemas,
        std::atomic<bool> *cancelFlag)
    {
        const String endpoint = buildEndpointUrl(config.baseUrl);
        const String payload = JSON::toString(buildRequestBody(config, systemPrompt, messages, toolSchemas), true);

        String headers = "Content-Type: application/json\r\nanthropic-version: 2023-06-01\r\n";
        if (config.apiKey.isNotEmpty())
        {
            headers += "x-api-key: " + config.apiKey + "\r\n";
        }

        int statusCode = 0;
        String err;
        const String respBody = Detail::Http::postJson(endpoint, headers, payload,
            config.timeoutMs, cancelFlag, this->streamLock, this->activeStream, statusCode, err);

        if (err.isNotEmpty())
        {
            LlmResponse res;
            res.statusCode = statusCode;
            res.errorMessage = err;
            return res;
        }
        return parseResponseBody(respBody, statusCode);
    }

    void AnthropicClient::cancelActiveRequest()
    {
        const ScopedLock lock(this->streamLock);
        if (this->activeStream != nullptr)
        {
            this->activeStream->cancel();
        }
    }

    UniquePointer<LlmClient> createLlmClient(LlmConfig::Provider provider)
    {
        if (provider == LlmConfig::Provider::Anthropic)
        {
            return make<AnthropicClient>();
        }
        return make<OpenAICompatibleClient>();
    }
}
