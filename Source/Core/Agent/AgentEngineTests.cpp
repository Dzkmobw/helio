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
