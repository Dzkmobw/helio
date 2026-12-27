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
#include "AgentMiniWindow.h"
#include "ContextBuilder.h"
#include "ProjectNode.h"

namespace AgentUI::Detail
{
    class ComposerEditor final : public TextEditor
    {
    public:
        std::function<void()> onSubmit;
        std::function<void()> onEscape;

        ComposerEditor()
        {
            this->setMultiLine(true, true);
            this->setReturnKeyStartsNewLine(true);
            this->setScrollbarsShown(true);
        }

        bool keyPressed(const KeyPress &key) override
        {
            if (key == KeyPress::returnKey && !key.getModifiers().isShiftDown())
            {
                if (this->onSubmit) this->onSubmit();
                return true;
            }
            if (key == KeyPress::escapeKey)
            {
                if (this->onEscape) this->onEscape();
                return true;
            }
            return TextEditor::keyPressed(key);
        }
    };
}

class AgentMiniWindow::ContentComponent final : public Component
{
public:

    explicit ContentComponent(AgentEngine::AgentRunner &runnerRef) : runner(runnerRef)
    {
        const auto bg = Colour(0xff1e1f24);
        const auto fieldBg = Colour(0xff292b32);
        const auto textCol = Colour(0xffe8eaed);
        const auto mutedCol = Colour(0xff9aa0a6);

        // Provider selector
        this->providerBox.addItem("OpenAI Compatible", 1);
        this->providerBox.addItem("Anthropic", 2);
        this->providerBox.setSelectedId(
            this->runner.getConfig().provider == AgentEngine::LlmConfig::Provider::Anthropic ? 2 : 1,
            dontSendNotification);
        this->providerBox.onChange = [this]()
        {
            const auto selected = (this->providerBox.getSelectedId() == 2)
                ? AgentEngine::LlmConfig::Provider::Anthropic
                : AgentEngine::LlmConfig::Provider::OpenAICompatible;
            const auto cur = this->baseUrlEditor.getText().trim();
            if (cur.isEmpty() ||
                cur == AgentEngine::LlmConfig::defaultBaseUrlFor(AgentEngine::LlmConfig::Provider::OpenAICompatible) ||
                cur == AgentEngine::LlmConfig::defaultBaseUrlFor(AgentEngine::LlmConfig::Provider::Anthropic))
            {
                this->baseUrlEditor.setText(AgentEngine::LlmConfig::defaultBaseUrlFor(selected), false);
            }
        };
        this->addAndMakeVisible(this->providerBox);

        auto setupField = [&](Label &lbl, const String &lblText, TextEditor &ed, const String &initial, bool secret = false)
        {
            lbl.setText(lblText, dontSendNotification);
            lbl.setColour(Label::textColourId, mutedCol);
            lbl.setFont(Font(12.f));
            this->addAndMakeVisible(lbl);

            ed.setColour(TextEditor::backgroundColourId, fieldBg);
            ed.setColour(TextEditor::textColourId, textCol);
            ed.setColour(TextEditor::outlineColourId, Colour(0xff3c3f4a));
            ed.setFont(Font(13.f));
            if (secret)
            {
                ed.setPasswordCharacter(0x2022);
            }
            ed.setText(initial, false);
            this->addAndMakeVisible(ed);
        };

        setupField(this->baseUrlLabel, "URL", this->baseUrlEditor, this->runner.getConfig().baseUrl);
        setupField(this->modelLabel, "Model", this->modelEditor, this->runner.getConfig().model);
        setupField(this->apiKeyLabel, "Key", this->apiKeyEditor, this->runner.getConfig().apiKey, true);

        this->followViewToggle.setButtonText(String::fromUTF8("跟随视图"));
        this->followViewToggle.setColour(ToggleButton::textColourId, textCol);
        this->followViewToggle.setToggleState(this->runner.getSettings().followView, dontSendNotification);
        this->followViewToggle.onClick = [this]()
        {
            this->runner.getSettings().followView = this->followViewToggle.getToggleState();
        };
        this->addAndMakeVisible(this->followViewToggle);

        this->resetButton.setButtonText(String::fromUTF8("新对话"));
        this->resetButton.onClick = [this]()
        {
            this->runner.reset();
            this->logEditor.clear();
            this->appendLog(String::fromUTF8("[已重置会话]"));
            this->updateControls();
        };
        this->addAndMakeVisible(this->resetButton);

        this->undoTurnButton.setButtonText(String::fromUTF8("撤销本轮"));
        this->undoTurnButton.onClick = [this]()
        {
            if (auto *proj = AgentEngine::ContextBuilder::findActiveProject())
            {
                if (this->runner.undoLastTurn(*proj))
                {
                    this->appendLog(String::fromUTF8("[已撤销本轮所有修改]"));
                }
                else
                {
                    this->appendLog(String::fromUTF8("[无法撤销本轮：撤销栈顶不是本轮事务]"));
                }
                this->updateControls();
            }
        };
        this->addAndMakeVisible(this->undoTurnButton);

        // Log area
        this->logEditor.setMultiLine(true, true);
        this->logEditor.setReadOnly(true);
        this->logEditor.setScrollbarsShown(true);
        this->logEditor.setColour(TextEditor::backgroundColourId, Colour(0xff16171b));
        this->logEditor.setColour(TextEditor::textColourId, textCol);
        this->logEditor.setColour(TextEditor::outlineColourId, Colour(0xff343742));
        // Use default sans-serif font so HelioTheme's CJK-capable typeface is used (monospaced Menlo breaks CJK glyphs in JUCE 7.0.2).
        this->logEditor.setFont(Font(13.5f));
        this->addAndMakeVisible(this->logEditor);

        // Composer
        this->composer.setColour(TextEditor::backgroundColourId, fieldBg);
        this->composer.setColour(TextEditor::textColourId, textCol);
        this->composer.setColour(TextEditor::outlineColourId, Colour(0xff4a4f5e));
        this->composer.setFont(Font(13.5f));
        this->composer.setTextToShowWhenEmpty(
            String::fromUTF8("输入编曲指令（Enter 发送，Shift+Enter 换行，Esc 停止）"),
            mutedCol);
        this->composer.onSubmit = [this]() { this->onSendOrStop(); };
        this->composer.onEscape = [this]()
        {
            if (this->runner.isRunning())
            {
                this->runner.stop();
                this->appendLog(String::fromUTF8("[已请求停止...]"));
                this->updateControls();
            }
        };
        this->addAndMakeVisible(this->composer);

        this->sendStopButton.setButtonText(String::fromUTF8("发送"));
        this->sendStopButton.setColour(TextButton::buttonColourId, Colour(0xff3b6ff5));
        this->sendStopButton.setColour(TextButton::textColourOffId, Colours::white);
        this->sendStopButton.onClick = [this]() { this->onSendOrStop(); };
        this->addAndMakeVisible(this->sendStopButton);

        this->statusLabel.setColour(Label::textColourId, mutedCol);
        this->statusLabel.setFont(Font(12.f));
        this->statusLabel.setText(String::fromUTF8("就绪 · ⌘L 开关浮窗"), dontSendNotification);
        this->addAndMakeVisible(this->statusLabel);

        this->runner.setEventCallback([this](const AgentEngine::AgentEvent &ev) {
            this->handleAgentEvent(ev);
        });

        this->appendLog(String::fromUTF8(
            "Helio Agent 调试浮窗已就绪\n"
            "- 支持 OpenAI Compatible 与 Anthropic 两种协议\n"
            "- 可从环境变量 HELIO_AGENT_PROVIDER / BASE_URL / MODEL / API_KEY 自动预填\n"
            "- 已挂载 21 个核心编曲工具，支持整轮 ⌘Z 撤销\n"));

        this->setColour(ResizableWindow::backgroundColourId, bg);
        this->updateControls();
        this->setSize(540, 660);
    }

    ~ContentComponent() override
    {
        this->runner.setEventCallback(nullptr);
    }

    void paint(Graphics &g) override
    {
        g.fillAll(Colour(0xff1e1f24));
    }

    void resized() override
    {
        auto area = this->getLocalBounds().reduced(10);

        // Row 1: provider + buttons
        auto row1 = area.removeFromTop(28);
        this->providerBox.setBounds(row1.removeFromLeft(170));
        row1.removeFromLeft(8);
        this->followViewToggle.setBounds(row1.removeFromLeft(110));
        this->undoTurnButton.setBounds(row1.removeFromRight(96));
        row1.removeFromRight(6);
        this->resetButton.setBounds(row1.removeFromRight(78));

        area.removeFromTop(6);

        // Row 2: URL
        auto row2 = area.removeFromTop(26);
        this->baseUrlLabel.setBounds(row2.removeFromLeft(44));
        this->baseUrlEditor.setBounds(row2);

        area.removeFromTop(5);

        // Row 3: Model + Key
        auto row3 = area.removeFromTop(26);
        auto leftHalf = row3.removeFromLeft(row3.getWidth() / 2 - 4);
        this->modelLabel.setBounds(leftHalf.removeFromLeft(44));
        this->modelEditor.setBounds(leftHalf);
        row3.removeFromLeft(8);
        this->apiKeyLabel.setBounds(row3.removeFromLeft(34));
        this->apiKeyEditor.setBounds(row3);

        area.removeFromTop(8);

        // Bottom: status + composer
        auto statusRow = area.removeFromBottom(20);
        this->statusLabel.setBounds(statusRow);

        area.removeFromBottom(4);

        auto composerRow = area.removeFromBottom(76);
        this->sendStopButton.setBounds(composerRow.removeFromRight(76).reduced(0, 12));
        composerRow.removeFromRight(8);
        this->composer.setBounds(composerRow);

        area.removeFromBottom(8);

        // Middle: log area
        this->logEditor.setBounds(area);
    }

    void updateControls()
    {
        const bool running = this->runner.isRunning();
        this->sendStopButton.setButtonText(running ? String::fromUTF8("停止") : String::fromUTF8("发送"));
        this->sendStopButton.setColour(TextButton::buttonColourId,
            running ? Colour(0xffc94949) : Colour(0xff3b6ff5));
        this->resetButton.setEnabled(!running);

        bool canUndo = false;
        if (auto *proj = AgentEngine::ContextBuilder::findActiveProject())
        {
            canUndo = this->runner.canUndoLastTurn(*proj);
        }
        this->undoTurnButton.setEnabled(canUndo);
    }

private:

    void appendLog(const String &line)
    {
        const bool wasEmpty = this->logEditor.isEmpty();
        this->logEditor.moveCaretToEnd();
        this->logEditor.insertTextAtCaret((wasEmpty ? "" : "\n") + line);
        this->logEditor.moveCaretToEnd();
    }

    void syncConfigFromUi()
    {
        AgentEngine::LlmConfig cfg = this->runner.getConfig();
        cfg.provider = (this->providerBox.getSelectedId() == 2)
            ? AgentEngine::LlmConfig::Provider::Anthropic
            : AgentEngine::LlmConfig::Provider::OpenAICompatible;
        cfg.baseUrl = this->baseUrlEditor.getText().trim();
        cfg.model = this->modelEditor.getText().trim();
        cfg.apiKey = this->apiKeyEditor.getText().trim();
        this->runner.setConfig(std::move(cfg));
        this->runner.getSettings().followView = this->followViewToggle.getToggleState();
    }

    void onSendOrStop()
    {
        if (this->runner.isRunning())
        {
            this->runner.stop();
            this->appendLog(String::fromUTF8("[已请求停止...]"));
            this->updateControls();
            return;
        }

        auto *project = AgentEngine::ContextBuilder::findActiveProject();
        if (project == nullptr)
        {
            this->appendLog(String::fromUTF8("[错误] 当前没有打开的工程，请先打开或新建一个工程。"));
            return;
        }

        this->syncConfigFromUi();
        const String prompt = this->composer.getText().trim();
        String err;
        if (!this->runner.submit(*project, prompt, err))
        {
            this->appendLog(String::fromUTF8("[错误] ") + err);
            this->statusLabel.setText(err, dontSendNotification);
            return;
        }

        this->composer.clear();
        this->appendLog(String::fromUTF8("\n[你] ") + prompt);
        this->statusLabel.setText(String::fromUTF8("运行中..."), dontSendNotification);
        this->updateControls();
    }

    void handleAgentEvent(const AgentEngine::AgentEvent &ev)
    {
        switch (ev.type)
        {
            case AgentEngine::AgentEvent::Type::Status:
                this->statusLabel.setText(ev.text, dontSendNotification);
                break;

            case AgentEngine::AgentEvent::Type::AssistantText:
                this->appendLog("[AI] " + ev.text);
                break;

            case AgentEngine::AgentEvent::Type::ToolStart:
                this->appendLog(String::fromUTF8("  → 工具 ") + ev.toolName + " " + ev.text);
                break;

            case AgentEngine::AgentEvent::Type::ToolEnd:
                this->appendLog(String::fromUTF8(ev.isError ? "  ✗ " : "  ✓ ") +
                    ev.toolName + " (" + String(ev.durationMs, 1) + " ms): " + ev.text);
                break;

            case AgentEngine::AgentEvent::Type::Finished:
            {
                String summary = String::fromUTF8("[结束: ") +
                    AgentEngine::loopTerminalToString(ev.terminal) +
                    " · tokens in=" + String(ev.inputTokens) +
                    " out=" + String(ev.outputTokens) + "]";
                if (ev.text.isNotEmpty())
                {
                    summary += " " + ev.text;
                }
                this->appendLog(summary);
                this->statusLabel.setText(
                    ev.isError ? (String::fromUTF8("出错: ") + ev.text)
                               : (String::fromUTF8("完成 · in ") + String(ev.inputTokens) +
                                  " / out " + String(ev.outputTokens)),
                    dontSendNotification);
                this->updateControls();
                break;
            }
        }
    }

    AgentEngine::AgentRunner &runner;

    ComboBox providerBox;
    ToggleButton followViewToggle;
    TextButton resetButton;
    TextButton undoTurnButton;

    Label baseUrlLabel;
    TextEditor baseUrlEditor;
    Label modelLabel;
    TextEditor modelEditor;
    Label apiKeyLabel;
    TextEditor apiKeyEditor;

    TextEditor logEditor;
    AgentUI::Detail::ComposerEditor composer;
    TextButton sendStopButton;
    Label statusLabel;
};

AgentMiniWindow::AgentMiniWindow(AgentEngine::AgentRunner &runner) :
    DocumentWindow("Helio Agent", Colour(0xff1e1f24),
        DocumentWindow::minimiseButton | DocumentWindow::closeButton)
{
    this->setUsingNativeTitleBar(true);
    this->content = new ContentComponent(runner);
    this->setContentOwned(this->content, true);
    this->setResizable(true, true);
    this->setResizeLimits(480, 440, 1200, 1200);
    this->centreWithSize(540, 660);
    this->setVisible(true);
}

AgentMiniWindow::~AgentMiniWindow()
{
    this->clearContentComponent();
}

void AgentMiniWindow::closeButtonPressed()
{
    this->setVisible(false);
}

void AgentMiniWindow::refreshUndoState()
{
    if (this->content != nullptr)
    {
        this->content->updateControls();
    }
}
