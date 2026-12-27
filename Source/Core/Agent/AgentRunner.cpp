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
#include "AgentRunner.h"
#include "ProjectNode.h"
#include "ContextBuilder.h"

namespace AgentEngine
{
    String AgentRunner::getDefaultSystemPrompt()
    {
        return String::fromUTF8(
            "You are the built-in AI music arrangement assistant inside Helio sequencer.\n"
            "Rules:\n"
            "- Positions use 1-indexed 'bar:beat' (quarter note = 1 beat, e.g. '1:1', '5:2.5').\n"
            "- Pitches use note name + octave with C4 = MIDI 60 (e.g. 'C4', 'F#3', 'Bb5').\n"
            "- Durations and positions must be multiples of 1/16 beat. True triplets are not supported.\n"
            "- transform_notes 'tuplets' repeats the same note N times inside its duration (NOT triplets).\n"
            "- Tempo range is 16-240 BPM; set_tempo overwrites existing tempo automation.\n"
            "- Batch full phrases in one add_notes call instead of adding notes one by one.\n"
            "- When the user says 'these' / 'selected', refer to the selection block in [Helio 状态].\n"
            "- Reply concisely in the user's language and summarize only the result."
        );
    }

    AgentRunner::AgentRunner() : Thread("HelioAgentRunner")
    {
        this->registry.registerCoreTools();
        this->config = LlmConfig::loadFromEnvironment();
        this->systemPrompt = getDefaultSystemPrompt();
        // Default debug behavior: do not block on modal dialogs unless host sets confirmHandler.
        this->settings.confirmDestructive = false;
    }

    AgentRunner::~AgentRunner()
    {
        this->stop();
    }

    void AgentRunner::setConfig(LlmConfig newConfig)
    {
        this->config = std::move(newConfig);
    }

    void AgentRunner::setEventCallback(AgentEventFn callback)
    {
        this->eventCallback = std::move(callback);
    }

    void AgentRunner::setConfirmHandler(ConfirmHandler handler)
    {
        this->confirmHandler = std::move(handler);
        this->settings.confirmDestructive = static_cast<bool>(this->confirmHandler);
    }

    void AgentRunner::reset()
    {
        this->stop();
        this->messages.clear();
        this->idMap.clear();
    }

    bool AgentRunner::canUndoLastTurn(const ProjectNode &project) const
    {
        return !this->running.load() &&
            this->turnManager.canUndoTurn(project, this->turnManager.getLastCompletedTurnId());
    }

    bool AgentRunner::undoLastTurn(ProjectNode &project)
    {
        if (this->running.load())
        {
            return false;
        }
        return this->turnManager.undoTurn(project, this->turnManager.getLastCompletedTurnId());
    }

    bool AgentRunner::submit(ProjectNode &project, const String &userPrompt, String &outError)
    {
        jassert(MessageManager::getInstance()->isThisTheMessageThread());

        if (this->running.load())
        {
            outError = String::fromUTF8("Agent 正在运行中，请先停止");
            return false;
        }

        const String trimmed = userPrompt.trim();
        if (trimmed.isEmpty())
        {
            outError = String::fromUTF8("请输入指令");
            return false;
        }

        if (this->config.model.trim().isEmpty())
        {
            outError = String::fromUTF8("请先填写 Model 名称");
            return false;
        }

        if (this->config.baseUrl.trim().isEmpty())
        {
            outError = String::fromUTF8("请先填写 Base URL");
            return false;
        }

        // Wait if previous thread is still winding down.
        if (this->isThreadRunning())
        {
            this->stopThread(2000);
        }

        this->activeProject = &project;
        this->activeSelection = ContextBuilder::captureSelection(project, this->idMap);
        const String statusHeader = ContextBuilder::buildStatusHeader(project, this->idMap, &this->activeSelection);

        // Start a single undo transaction for the entire turn.
        this->turnManager.beginTurn(project);

        this->messages.add(AgentMessage::userText(statusHeader + "\n\n" + trimmed));

        this->cancelFlag.store(false);
        this->running.store(true);
        this->startThread();
        return true;
    }

    void AgentRunner::stop()
    {
        this->cancelFlag.store(true);
        {
            const ScopedLock lock(this->clientLock);
            if (this->activeClient != nullptr)
            {
                this->activeClient->cancelActiveRequest();
            }
        }
        if (this->isThreadRunning())
        {
            this->stopThread(5000);
        }
        this->running.store(false);
    }

    void AgentRunner::emitOnMessageThread(AgentEvent event)
    {
        if (!this->eventCallback)
        {
            return;
        }
        auto cb = this->eventCallback;
        MessageManager::callAsync([cb, event = std::move(event)]() {
            cb(event);
        });
    }

    AgentToolResult AgentRunner::dispatchToolToMessageThread(const String &name, const var &input)
    {
        if (this->cancelFlag.load())
        {
            return AgentToolResult::error("cancelled by user");
        }

        struct DispatchState final
        {
            WaitableEvent done;
            AgentToolResult toolResult;
            std::atomic<bool> abandoned { false };
        };

        auto state = std::make_shared<DispatchState>();
        WeakReference<TreeNode> projRef = this->activeProject;

        MessageManager::callAsync([this, state, projRef, name, input]()
        {
            if (state->abandoned.load())
            {
                state->done.signal();
                return;
            }
            if (auto *proj = dynamic_cast<ProjectNode *>(projRef.get()))
            {
                AgentToolContext ctx {
                    *proj,
                    this->idMap,
                    this->changeRecorder,
                    this->visualDriver,
                    this->settings,
                    this->activeSelection,
                    this->confirmHandler,
                    nullptr
                };
                state->toolResult = this->registry.execute(name, input, ctx);
                if (!state->toolResult.isError && state->toolResult.changes.hasAnyChange())
                {
                    this->turnManager.markTurnModified();
                }
            }
            else
            {
                state->toolResult = AgentToolResult::error("project is no longer active");
            }
            state->done.signal();
        });

        while (!state->done.wait(100))
        {
            if (this->cancelFlag.load() || this->threadShouldExit())
            {
                state->abandoned.store(true);
                return AgentToolResult::error("cancelled by user");
            }
        }

        return state->toolResult;
    }

    void AgentRunner::run()
    {
        const LlmConfig cfgCopy = this->config;
        const String sysCopy = this->systemPrompt;
        const var schemas = this->registry.exportToolSchemas();

        auto client = createLlmClient(cfgCopy.provider);
        LlmClient *clientPtr = client.get();
        {
            const ScopedLock lock(this->clientLock);
            this->activeClient = std::move(client);
        }

        const auto loopResult = AgentLoop::run(
            *clientPtr,
            cfgCopy,
            sysCopy,
            this->messages,
            schemas,
            [this](const String &toolName, const var &toolInput) {
                return this->dispatchToolToMessageThread(toolName, toolInput);
            },
            [this](const AgentEvent &ev) {
                // Finished event is re-emitted after turnManager.endTurn() on the message thread.
                if (ev.type != AgentEvent::Type::Finished)
                {
                    this->emitOnMessageThread(ev);
                }
            },
            &this->cancelFlag);

        {
            const ScopedLock lock(this->clientLock);
            this->activeClient = nullptr;
        }

        // Finalize TurnManager transaction on message thread, emitting Finished AFTER endTurn
        // so UI's Undo button immediately sees the merged transaction at top of UndoStack.
        const bool anyChange = loopResult.anyProjectChange;
        WeakReference<TreeNode> projRef = this->activeProject;
        auto cbCopy = this->eventCallback;
        const auto terminal = loopResult.terminal;
        const auto errMsg = loopResult.errorMessage;
        const int inTok = loopResult.totalInputTokens;
        const int outTok = loopResult.totalOutputTokens;

        this->running.store(false);

        MessageManager::callAsync([this, projRef, anyChange, cbCopy, terminal, errMsg, inTok, outTok]() {
            if (auto *proj = dynamic_cast<ProjectNode *>(projRef.get()))
            {
                this->turnManager.endTurn(*proj, anyChange);
            }
            if (cbCopy)
            {
                AgentEvent done;
                done.type = AgentEvent::Type::Finished;
                done.terminal = terminal;
                done.text = errMsg;
                done.isError = (terminal == LoopTerminal::ModelError);
                done.inputTokens = inTok;
                done.outputTokens = outTok;
                cbCopy(done);
            }
        });
    }
}
