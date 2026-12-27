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
#include "MusicNotation.h"
#include "NoteSubset.h"
#include "AgentIdMap.h"
#include "ToolRegistry.h"
#include "AudioExporter.h"
#include "TurnManager.h"
#include "ContextBuilder.h"
#include "LlmClient.h"
#include "AgentLoop.h"

#if JUCE_UNIT_TESTS

namespace AgentEngine::Detail::Tests
{
    inline AudioBuffer<float> makeSineWithSilence(double sampleRate,
        double bar1Sec, double bar2Sec, float amplitude)
    {
        const int n1 = static_cast<int>(std::round(bar1Sec * sampleRate));
        const int n2 = static_cast<int>(std::round(bar2Sec * sampleRate));
        AudioBuffer<float> buf(2, n1 + n2);
        buf.clear();
        constexpr double freq = 440.0;
        for (int i = 0; i < n1; ++i)
        {
            const float s = amplitude * static_cast<float>(std::sin(2.0 * MathConstants<double>::pi * freq * i / sampleRate));
            buf.setSample(0, i, s);
            buf.setSample(1, i, s);
        }
        return buf;
    }
}

class AgentEngineUnitTests final : public UnitTest
{
public:
    AgentEngineUnitTests() : UnitTest("Agent engine tests", UnitTestCategories::helio) {}

    void runTest() override
    {
        using namespace AgentEngine;

        beginTest("MusicNotation: bar:beat <-> beat (4/4 and meter change)");
        {
            const auto defaultMap = MusicNotation::buildDefaultTimeSignatureMap();
            expectWithinAbsoluteError(MusicNotation::barBeatToBeat({ 1, 1.f }, defaultMap), 0.f, 1e-4f);
            expectWithinAbsoluteError(MusicNotation::barBeatToBeat({ 2, 1.f }, defaultMap), 4.f, 1e-4f);
            expectWithinAbsoluteError(MusicNotation::barBeatToBeat({ 5, 2.5f }, defaultMap), 17.5f, 1e-4f);

            const auto bb = MusicNotation::beatToBarBeat(17.5f, defaultMap);
            expectEquals(bb.bar, 5);
            expectWithinAbsoluteError(bb.beat, 2.5f, 1e-4f);

            // Meter change at bar 3 (beat 8): switch to 3/4 (bar length 3 beats)
            Array<TimeSignatureSegment> customMap;
            customMap.add({ 0.f, 1, 4, 4, 4.f });
            customMap.add({ 8.f, 3, 3, 4, 3.f });
            expectWithinAbsoluteError(MusicNotation::barBeatToBeat({ 3, 1.f }, customMap), 8.f, 1e-4f);
            expectWithinAbsoluteError(MusicNotation::barBeatToBeat({ 4, 1.f }, customMap), 11.f, 1e-4f);
            expectWithinAbsoluteError(MusicNotation::barBeatToBeat({ 5, 2.f }, customMap), 15.f, 1e-4f);

            const auto bb5 = MusicNotation::beatToBarBeat(15.f, customMap);
            expectEquals(bb5.bar, 5);
            expectWithinAbsoluteError(bb5.beat, 2.f, 1e-4f);
        }

        beginTest("MusicNotation: parsing bar:beat, bar ranges, pitches, durations");
        {
            BarBeat bb;
            String err;
            expect(MusicNotation::parseBarBeat("5:2.5", bb, err));
            expectEquals(bb.bar, 5);
            expectWithinAbsoluteError(bb.beat, 2.5f, 1e-4f);
            expect(!MusicNotation::parseBarBeat("1:1.333", bb, err)); // non-1/16 grid rejected
            expect(!MusicNotation::parseBarBeat("0:1", bb, err));

            BarRange br;
            expect(MusicNotation::parseBarRange("1-8", br, err));
            expectEquals(br.startBar, 1);
            expectEquals(br.endBar, 8);
            expect(MusicNotation::parseBarRange("4", br, err));
            expectEquals(br.startBar, 4);
            expectEquals(br.endBar, 4);
            expect(!MusicNotation::parseBarRange("9-4", br, err));

            int key = -1;
            expect(MusicNotation::parseNoteName("C4", 128, key, err));
            expectEquals(key, 60);
            expect(MusicNotation::parseNoteName("B#3", 128, key, err));
            expectEquals(key, 60);
            expect(MusicNotation::parseNoteName("Cb4", 128, key, err));
            expectEquals(key, 59);
            expect(MusicNotation::parseNoteName("F#5", 128, key, err));
            expectEquals(key, 78);
            expect(MusicNotation::parseNoteName("Bb2", 128, key, err));
            expectEquals(key, 46);
            expectEquals(MusicNotation::formatMidiKey(60), String("C4"));
            expectEquals(MusicNotation::formatMidiKey(61), String("C#4"));
            expect(!MusicNotation::parseNoteName("C10", 128, key, err));

            float dur = 0.f;
            expect(MusicNotation::parseDuration("1/4", dur, err));
            expectWithinAbsoluteError(dur, 1.f, 1e-4f);
            expect(MusicNotation::parseDuration("1/8", dur, err));
            expectWithinAbsoluteError(dur, 0.5f, 1e-4f);
            expect(MusicNotation::parseDuration("3/8", dur, err));
            expectWithinAbsoluteError(dur, 1.5f, 1e-4f);
            expect(MusicNotation::parseDuration("1", dur, err));
            expectWithinAbsoluteError(dur, 4.f, 1e-4f);
            expect(MusicNotation::parseDuration(var(2.0), dur, err));
            expectWithinAbsoluteError(dur, 2.f, 1e-4f);
            expect(!MusicNotation::parseDuration("1/3", dur, err)); // triplet not representable
            expect(!MusicNotation::parseDuration("1/128", dur, err)); // shorter than 1/16 beat
            expectEquals(MusicNotation::formatDuration(1.f), String("1/4"));
            expectEquals(MusicNotation::formatDuration(0.5f), String("1/8"));
            expectEquals(MusicNotation::formatDuration(4.f), String("1"));

            expectEquals(MusicNotation::normalizeScaleAlias("major"), String("Ionian"));
            expectEquals(MusicNotation::normalizeScaleAlias("minor"), String("Aeolian"));
            expectEquals(MusicNotation::normalizeScaleAlias("natural minor"), String("Aeolian"));
            expectEquals(MusicNotation::normalizeScaleAlias("Dorian"), String("Dorian"));
        }

        beginTest("AgentIdMap & NoteSubset basics");
        {
            AgentIdMap ids;
            const String t1 = ids.getOrAssignTrackId("track-uuid-a");
            const String t1Again = ids.getOrAssignTrackId("track-uuid-a");
            const String t2 = ids.getOrAssignTrackId("track-uuid-b");
            expectEquals(t1, String("t1"));
            expectEquals(t1Again, String("t1"));
            expectEquals(t2, String("t2"));
            expectEquals(ids.resolveInternalTrackId("t1"), String("track-uuid-a"));

            const String n1 = ids.getOrAssignNoteId("track-uuid-a", 42);
            AgentIdMap::EventRef ref;
            expect(ids.resolveNoteRef(n1, ref));
            expectEquals(ref.trackId, String("track-uuid-a"));
            expectEquals(ref.eventId, static_cast<MidiEvent::Id>(42));

            Array<Note> notes;
            notes.add(Note(nullptr, 60, 0.f, 1.f, 0.5f));
            notes.add(Note(nullptr, 64, 1.f, 1.f, 0.6f));
            NoteSubset subset(notes);
            expectEquals(subset.size(), 2);
            expectEquals(subset.getNoteUnchecked(0).getKey(), 60);
            expectEquals(subset.getNoteUnchecked(1).getKey(), 64);
        }

        beginTest("ToolRegistry schema validation");
        {
            auto *schema = new DynamicObject();
            schema->setProperty("type", "object");
            auto *props = new DynamicObject();
            auto *bpmProp = new DynamicObject();
            bpmProp->setProperty("type", "integer");
            props->setProperty("bpm", var(bpmProp));
            schema->setProperty("properties", var(props));
            Array<var> req;
            req.add("bpm");
            schema->setProperty("required", req);
            const var schemaVar(schema);

            String err;
            auto *okInput = new DynamicObject();
            okInput->setProperty("bpm", 120);
            expect(ToolRegistry::validateInput(schemaVar, var(okInput), err));

            auto *badType = new DynamicObject();
            badType->setProperty("bpm", "fast");
            expect(!ToolRegistry::validateInput(schemaVar, var(badType), err));

            auto *missing = new DynamicObject();
            expect(!ToolRegistry::validateInput(schemaVar, var(missing), err));
        }

        beginTest("AudioExporter: mono mix, resample 48k->16k, WAV/FLAC/OGG, stats");
        {
            const auto src = Detail::Tests::makeSineWithSilence(48000.0, 1.0, 1.0, 0.5f);
            const File tmpDir = File::getSpecialLocation(File::tempDirectory).getChildFile("helio-agent-unit-test");
            tmpDir.createDirectory();

            Array<std::pair<int, Range<double>>> barRanges;
            barRanges.add({ 1, Range<double>(0.0, 1.0) });
            barRanges.add({ 2, Range<double>(1.0, 2.0) });

            for (const auto fmt : { RenderFormat::WAV, RenderFormat::FLAC, RenderFormat::OGG })
            {
                AudioExportOptions opts;
                opts.format = fmt;
                opts.targetSampleRate = 16000.0;
                opts.maxDurationSeconds = 10.0;

                const File outFile = tmpDir.getChildFile("test" + AudioExporter::getFileExtension(fmt));
                const auto res = AudioExporter::transcodeAndAnalyzeBuffer(src, 48000.0, outFile, opts, barRanges);
                expect(res.success, res.errorMessage);
                expect(outFile.existsAsFile());
                expect(res.stats.fileSizeBytes > 0);
                expectWithinAbsoluteError(res.stats.durationSeconds, 2.0, 0.05);
                const double expectedRate = (fmt == RenderFormat::OGG) ? 44100.0 : 16000.0;
                expectWithinAbsoluteError(res.stats.sampleRate, expectedRate, 1.0);
                expectWithinAbsoluteError(res.stats.peakDbfs, -6.02f, 0.5f);
                expectEquals(res.stats.clippingSamples, 0);
                expectEquals(res.stats.silentBars.size(), 1);
                expectEquals(res.stats.silentBars.getFirst(), 2);
            }

            // Clipping detection test
            const auto clipped = Detail::Tests::makeSineWithSilence(16000.0, 0.5, 0.0, 1.2f);
            const auto clipStats = AudioExporter::analyzeBuffer(clipped, 16000.0, {}, 0.005f);
            expect(clipStats.clippingSamples > 0);

            tmpDir.deleteRecursively();
        }

        beginTest("OpenAICompatibleClient: URL, request body, response parsing");
        {
            expectEquals(OpenAICompatibleClient::buildEndpointUrl("https://api.openai.com"),
                String("https://api.openai.com/v1/chat/completions"));
            expectEquals(OpenAICompatibleClient::buildEndpointUrl("https://proxy.local/v1/"),
                String("https://proxy.local/v1/chat/completions"));
            expectEquals(OpenAICompatibleClient::buildEndpointUrl("https://proxy.local/v1/chat/completions"),
                String("https://proxy.local/v1/chat/completions"));

            LlmConfig cfg;
            cfg.provider = LlmConfig::Provider::OpenAICompatible;
            cfg.model = "gpt-4o-mini";

            Array<AgentMessage> msgs;
            msgs.add(AgentMessage::userText("Write 4 bars"));
            AgentMessage asst;
            asst.role = AgentRole::Assistant;
            asst.blocks.add(AgentContentBlock::makeText("Checking project."));
            auto *inp = new DynamicObject();
            inp->setProperty("bpm", 110);
            asst.blocks.add(AgentContentBlock::makeToolUse("call_1", "set_tempo", var(inp)));
            msgs.add(asst);
            Array<AgentContentBlock> trs;
            trs.add(AgentContentBlock::makeToolResult("call_1", "set project tempo to 110 BPM", false));
            msgs.add(AgentMessage::toolResults(trs));

            ToolRegistry reg;
            reg.registerCoreTools();
            const var reqBody = OpenAICompatibleClient::buildRequestBody(cfg, "sys prompt", msgs, reg.exportToolSchemas());
            const String reqJson = JSON::toString(reqBody, true);
            var reparsed;
            expect(JSON::parse(reqJson, reparsed).wasOk());
            expect(reqJson.contains("\"role\"") && reqJson.contains("\"system\""));
            expect(reqJson.contains("\"tool_calls\""));
            expect(reqJson.contains("\"tool_call_id\"") && reqJson.contains("\"call_1\""));
            expect(reqJson.contains("\"type\"") && reqJson.contains("\"function\""));
            expectEquals(reqBody["model"].toString(), String("gpt-4o-mini"));
            expect(reqBody["messages"].getArray() != nullptr && reqBody["messages"].getArray()->size() == 4);

            const String okResp = R"({
                "usage": {"prompt_tokens": 120, "completion_tokens": 35},
                "choices": [{
                    "message": {
                        "role": "assistant",
                        "content": "Adding tempo now.",
                        "tool_calls": [{
                            "id": "call_99",
                            "type": "function",
                            "function": {"name": "set_tempo", "arguments": "{\"bpm\":100}"}
                        }]
                    }
                }]
            })";
            const auto parsed = OpenAICompatibleClient::parseResponseBody(okResp, 200);
            expect(parsed.ok);
            expectEquals(parsed.inputTokens, 120);
            expectEquals(parsed.outputTokens, 35);
            expectEquals(parsed.text, String("Adding tempo now."));
            expectEquals(parsed.toolUses.size(), 1);
            expectEquals(parsed.toolUses.getReference(0).toolName, String("set_tempo"));
            expectEquals(static_cast<int>(parsed.toolUses.getReference(0).toolInput["bpm"]), 100);

            const auto errParsed = OpenAICompatibleClient::parseResponseBody(
                R"({"error":{"message":"invalid api key"}})", 401);
            expect(!errParsed.ok);
            expect(errParsed.errorMessage.contains("401"));
            expect(errParsed.errorMessage.contains("invalid api key"));
        }

        beginTest("AnthropicClient: URL, request body, response parsing");
        {
            expectEquals(AnthropicClient::buildEndpointUrl("https://api.anthropic.com"),
                String("https://api.anthropic.com/v1/messages"));
            expectEquals(AnthropicClient::buildEndpointUrl("https://gw.local/v1/"),
                String("https://gw.local/v1/messages"));
            expectEquals(AnthropicClient::buildEndpointUrl("https://gw.local/v1/messages"),
                String("https://gw.local/v1/messages"));

            LlmConfig cfg;
            cfg.provider = LlmConfig::Provider::Anthropic;
            cfg.model = "claude-sonnet-4-20250514";

            Array<AgentMessage> msgs;
            msgs.add(AgentMessage::userText("Add bass"));
            AgentMessage asst;
            asst.role = AgentRole::Assistant;
            asst.blocks.add(AgentContentBlock::makeToolUse("tu_1", "get_project", var(new DynamicObject())));
            msgs.add(asst);
            Array<AgentContentBlock> trs;
            trs.add(AgentContentBlock::makeToolResult("tu_1", "boom", true));
            msgs.add(AgentMessage::toolResults(trs));

            ToolRegistry reg;
            reg.registerCoreTools();
            const var reqBody = AnthropicClient::buildRequestBody(cfg, "sys", msgs, reg.exportToolSchemas());
            const String reqJson = JSON::toString(reqBody, true);
            var reparsed;
            expect(JSON::parse(reqJson, reparsed).wasOk());
            expectEquals(reqBody["system"].toString(), String("sys"));
            expect(reqJson.contains("\"tool_use\""));
            expect(reqJson.contains("\"tool_result\""));
            expect(reqJson.contains("\"is_error\"") && reqJson.contains("true"));
            expect(reqJson.contains("\"input_schema\""));
            expect(reqBody["messages"].getArray() != nullptr && reqBody["messages"].getArray()->size() == 3);

            const String okResp = R"({
                "usage": {"input_tokens": 200, "output_tokens": 50},
                "content": [
                    {"type": "text", "text": "Creating track."},
                    {"type": "tool_use", "id": "tu_7", "name": "create_track", "input": {"name": "Bass"}}
                ]
            })";
            const auto parsed = AnthropicClient::parseResponseBody(okResp, 200);
            expect(parsed.ok);
            expectEquals(parsed.inputTokens, 200);
            expectEquals(parsed.outputTokens, 50);
            expectEquals(parsed.text, String("Creating track."));
            expectEquals(parsed.toolUses.size(), 1);
            expectEquals(parsed.toolUses.getReference(0).id, String("tu_7"));
            expectEquals(parsed.toolUses.getReference(0).toolInput["name"].toString(), String("Bass"));
        }

        beginTest("AgentLoop: multi-step tool loop, maxTurns, abort orphan backfill");
        {
            struct ScriptedClient final : public LlmClient
            {
                Array<LlmResponse> queue;
                int idx = 0;
                std::function<void()> onSend;

                LlmResponse sendMessage(const LlmConfig &, const String &,
                    const Array<AgentMessage> &, const var &, std::atomic<bool> *) override
                {
                    if (this->onSend) this->onSend();
                    if (this->idx < this->queue.size())
                        return this->queue.getReference(this->idx++);
                    LlmResponse done;
                    done.ok = true;
                    done.text = "Done!";
                    return done;
                }
                void cancelActiveRequest() override {}
            };

            // 1. Multi-step tool execution -> Completed
            ScriptedClient c1;
            LlmResponse step1;
            step1.ok = true;
            step1.inputTokens = 10;
            step1.outputTokens = 5;
            step1.toolUses.add(AgentContentBlock::makeToolUse("id1", "set_tempo", var(new DynamicObject())));
            c1.queue.add(step1);
            LlmResponse step2;
            step2.ok = true;
            step2.inputTokens = 20;
            step2.outputTokens = 10;
            step2.text = "All set.";
            c1.queue.add(step2);

            Array<AgentMessage> history;
            history.add(AgentMessage::userText("go"));
            std::atomic<bool> cancel { false };
            int toolRuns = 0;
            const auto res1 = AgentLoop::run(c1, LlmConfig {}, "sys", history, var(),
                [&](const String &, const var &) { toolRuns++; return AgentToolResult::ok("ok"); },
                nullptr, &cancel);
            expect(res1.terminal == LoopTerminal::Completed);
            expectEquals(res1.turnsExecuted, 2);
            expectEquals(res1.toolCallsExecuted, 1);
            expectEquals(toolRuns, 1);
            expectEquals(res1.totalInputTokens, 30);
            expectEquals(res1.totalOutputTokens, 15);

            // 2. Abort mid-tools backfills orphan tool_result blocks
            ScriptedClient c2;
            LlmResponse twoTools;
            twoTools.ok = true;
            twoTools.toolUses.add(AgentContentBlock::makeToolUse("tA", "tool_a", var(new DynamicObject())));
            twoTools.toolUses.add(AgentContentBlock::makeToolUse("tB", "tool_b", var(new DynamicObject())));
            c2.queue.add(twoTools);

            Array<AgentMessage> h2;
            h2.add(AgentMessage::userText("go"));
            std::atomic<bool> cancel2 { false };
            const auto res2 = AgentLoop::run(c2, LlmConfig {}, "sys", h2, var(),
                [&](const String &, const var &) {
                    cancel2.store(true); // cancel after first tool
                    return AgentToolResult::ok("ran first");
                },
                nullptr, &cancel2);
            expect(res2.terminal == LoopTerminal::AbortedTools);
            expectEquals(res2.toolCallsExecuted, 1);
            // Last message must be User message containing BOTH tA and backfilled error tB
            expect(!h2.isEmpty());
            const auto &lastMsg = h2.getReference(h2.size() - 1);
            expect(lastMsg.role == AgentRole::User);
            expectEquals(lastMsg.blocks.size(), 2);
            expectEquals(lastMsg.blocks.getReference(0).id, String("tA"));
            expect(!lastMsg.blocks.getReference(0).isError);
            expectEquals(lastMsg.blocks.getReference(1).id, String("tB"));
            expect(lastMsg.blocks.getReference(1).isError);

            // 3. MaxTurns guard
            ScriptedClient c3;
            c3.queue.add(step1);
            c3.queue.add(step1);
            Array<AgentMessage> h3;
            h3.add(AgentMessage::userText("loop"));
            AgentLoopOptions opts;
            opts.maxTurns = 1;
            std::atomic<bool> cancel3 { false };
            const auto res3 = AgentLoop::run(c3, LlmConfig {}, "sys", h3, var(),
                [](const String &, const var &) { return AgentToolResult::ok("ok"); },
                nullptr, &cancel3, opts);
            expect(res3.terminal == LoopTerminal::MaxTurns);
            expectEquals(res3.turnsExecuted, 1);
        }
    }
};

static AgentEngineUnitTests agentEngineUnitTests;

#endif // JUCE_UNIT_TESTS

#if JUCE_DEBUG

#include "ProjectNode.h"
#include "PianoTrackNode.h"
#include "PianoSequence.h"
#include "ProjectTimeline.h"
#include "UndoStack.h"
#include "Workspace.h"
#include "RootNode.h"

namespace AgentEngine
{
    int runEngineSelfTest()
    {
        auto log = [](const String &msg)
        {
            std::cout << "[AgentEngineSelfTest] " << msg.toStdString() << std::endl;
        };

        int failures = 0;
        auto check = [&](bool cond, const String &label)
        {
            if (cond)
            {
                log("PASS: " + label);
            }
            else
            {
                log("FAIL: " + label);
                ++failures;
            }
        };

        if (!App::isWorkspaceInitialized())
        {
            log("Workspace not initialized; aborting self-test");
            return 1;
        }

        // Create temporary empty project via ProjectNode directly (never touches user recent list).
        auto tempProject = make<ProjectNode>("AgentSelfTestProject", Uuid().toString());
        tempProject->getUndoStack()->clearUndoHistory();

        AgentIdMap idMap;
        ChangeRecorder recorder;
        VisualDriver driver;
        driver.enabled = false; // headless self-test
        AgentEngineSettings settings;
        settings.confirmDestructive = false;
        settings.followView = false;

        ToolRegistry registry;
        registry.registerCoreTools();
        TurnManager turnManager;

        AgentToolContext ctx { *tempProject, idMap, recorder, driver, settings, {}, nullptr, nullptr };

        auto makeObj = [](std::initializer_list<std::pair<const char *, var>> kvs) -> var
        {
            auto *o = new DynamicObject();
            for (const auto &kv : kvs) o->setProperty(kv.first, kv.second);
            return var(o);
        };

        // --- Turn 1: create track, add notes, modify, transform, timeline ---
        turnManager.beginTurn(*tempProject);

        auto rCreate = registry.execute("create_track", makeObj({ { "name", "Piano" } }), ctx);
        check(!rCreate.isError, "create_track: " + rCreate.summary);
        turnManager.markTurnModified();
        const String tid = rCreate.details["id"].toString();
        String findErr;
        auto *pianoTrack = idMap.findPianoTrackNode(*tempProject, tid, findErr);
        check(pianoTrack != nullptr && static_cast<PianoSequence *>(pianoTrack->getSequence())->isEmpty(),
            "create_track has 0 placeholder notes");

        // Verify empty project tempo & add notes
        Array<var> noteList;
        const char *pitches[] = { "C4", "E4", "G4", "B4", "C5", "B4", "G4", "E4" };
        for (int i = 0; i < 8; ++i)
        {
            noteList.add(makeObj({
                { "p", pitches[i] },
                { "t", String(1 + (i / 4)) + ":" + String(1 + (i % 4)) },
                { "d", "1/4" }
            }));
        }
        auto rAdd = registry.execute("add_notes", makeObj({ { "track", tid }, { "notes", noteList } }), ctx);
        check(!rAdd.isError && rAdd.changes.hasAnyChange() && rAdd.summary.contains("added 8 notes"),
            "add_notes: " + rAdd.summary + " (" + String(rAdd.durationMs, 1) + "ms)");

        auto rGetNotes = registry.execute("get_notes", makeObj({ { "track", tid } }), ctx);
        check(!rGetNotes.isError && rGetNotes.summary.contains("8 notes"), "get_notes: 8 notes");

        auto rTempo = registry.execute("set_tempo", makeObj({ { "bpm", 100 } }), ctx);
        check(!rTempo.isError, "set_tempo: " + rTempo.summary);

        auto rKey = registry.execute("set_key", makeObj({ { "bar", 1 }, { "root", "C" }, { "scale", "major" } }), ctx);
        check(!rKey.isError, "set_key major->Ionian: " + rKey.summary);

        auto rTs = registry.execute("set_time_signature", makeObj({ { "bar", 1 }, { "numerator", 4 }, { "denominator", 4 } }), ctx);
        check(!rTs.isError, "set_time_signature: " + rTs.summary);

        auto rMarker = registry.execute("add_marker", makeObj({ { "bar", 1 }, { "text", "Verse" } }), ctx);
        check(!rMarker.isError, "add_marker: " + rMarker.summary);

        auto rEditMarker = registry.execute("edit_timeline_event", makeObj({ { "type", "marker" }, { "bar", 1 }, { "text", "Intro" } }), ctx);
        check(!rEditMarker.isError, "edit_timeline_event: " + rEditMarker.summary);

        auto rTrans = registry.execute("transform_notes", makeObj({
            { "track", tid },
            { "target", "1-2" },
            { "op", "transpose" },
            { "params", makeObj({ { "semitones", 12 } }) }
        }), ctx);
        check(!rTrans.isError, "transform_notes transpose: " + rTrans.summary);

        auto rVel = registry.execute("transform_notes", makeObj({
            { "track", tid },
            { "target", "all" },
            { "op", "velocity" },
            { "params", makeObj({ { "mode", "fade_out" }, { "factor", 0.35 } }) }
        }), ctx);
        check(!rVel.isError, "transform_notes velocity fade_out: " + rVel.summary);

        auto rCopy = registry.execute("copy_bars", makeObj({ { "from", "1-2" }, { "to_bar", 3 } }), ctx);
        check(!rCopy.isError && rCopy.summary.contains("copied 8 notes"), "copy_bars: " + rCopy.summary);

        // Runtime doc section 6 check #1: tempo beyond original project end after set_tempo
        const double tBar1 = tempProject->getTransport().findTimeAt(0.f);
        const double tBar4 = tempProject->getTransport().findTimeAt(12.f); // 12 beats @ 100 BPM = 7200 ms
        log("Doc Q1 (tempo beyond original end): 12 beats delta = " + String(tBar4 - tBar1, 1) + " ms (expected 7200 ms @ 100 BPM)");
        check(std::abs((tBar4 - tBar1) - 7200.0) < 20.0, "tempo holds constant at 100 BPM after adding bars");

        auto rProj = registry.execute("get_project", makeObj({}), ctx);
        check(!rProj.isError, "get_project summary:\n" + rProj.summary);

        const bool merged = turnManager.endTurn(*tempProject, true);
        check(merged, "TurnManager merged turn into single undo transaction");

        // Verify single undo reverts the entire turn
        const auto turnId = turnManager.getLastCompletedTurnId();
        check(turnManager.canUndoTurn(*tempProject, turnId), "canUndoTurn is true at top of UndoStack");
        const bool undone = turnManager.undoTurn(*tempProject, turnId);
        check(undone && tempProject->findChildrenOfType<PianoTrackNode>().isEmpty(),
            "single undo reverted entire turn (0 piano tracks left)");

        // Verify tool schemas export cleanly as JSON
        const String schemaJson = JSON::toString(registry.exportToolSchemas(), true);
        check(schemaJson.contains("add_notes") && schemaJson.contains("render_audio") && schemaJson.contains("run_command"),
            "tool schemas export (" + String(registry.getTools().size()) + " tools, " + String(schemaJson.length()) + " bytes)");

        // Clean up temporary project document file generated by ProjectNode autosave/destructor
        tempProject.reset();
        const File tempDoc = File::getSpecialLocation(File::userDocumentsDirectory)
            .getChildFile("Helio/AgentSelfTestProject.helio");
        if (tempDoc.existsAsFile())
        {
            tempDoc.deleteFile();
        }

        // Check doc section 6 Q3: emptyProject template track count (inspect embedded BinaryData if present)
        log("Self-test completed with " + String(failures) + " failure(s).");
        return failures;
    }
}

int runAgentEngineSelfTestWrapper()
{
    return AgentEngine::runEngineSelfTest();
}

#endif // JUCE_DEBUG
