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
#include "ToolRegistry.h"
#include "NoteSubset.h"
#include "MusicNotation.h"
#include "ContextBuilder.h"
#include "AudioExporter.h"
#include "ProjectNode.h"
#include "ProjectMetadata.h"
#include "ProjectTimeline.h"
#include "MidiTrackNode.h"
#include "PianoTrackNode.h"
#include "AutomationTrackNode.h"
#include "PianoSequence.h"
#include "KeySignaturesSequence.h"
#include "TimeSignaturesSequence.h"
#include "AnnotationsSequence.h"
#include "Note.h"
#include "Clip.h"
#include "Pattern.h"
#include "Transport.h"
#include "UndoStack.h"
#include "PianoTrackActions.h"
#include "SequencerOperations.h"
#include "Workspace.h"
#include "AudioCore.h"
#include "Config.h"
#include "ScalesCollection.h"
#include "CommandIDs.h"
#include "PianoRoll.h"
#include "PatternRoll.h"
#include "PatternEditorNode.h"

namespace AgentEngine::Detail::CoreTools
{
    inline var makeSchema(std::initializer_list<std::pair<const char *, var>> props, const StringArray &required = {})
    {
        auto *schema = new DynamicObject();
        schema->setProperty("type", "object");

        auto *propsObj = new DynamicObject();
        for (const auto &kv : props)
        {
            propsObj->setProperty(kv.first, kv.second);
        }
        schema->setProperty("properties", var(propsObj));

        if (!required.isEmpty())
        {
            Array<var> reqArr;
            for (const auto &r : required)
            {
                reqArr.add(r);
            }
            schema->setProperty("required", reqArr);
        }
        return var(schema);
    }

    inline var prop(const String &type, const String &desc)
    {
        auto *o = new DynamicObject();
        o->setProperty("type", type);
        o->setProperty("description", desc);
        return var(o);
    }

    inline bool ensureTwelveTone(const ProjectNode &project, int &outMaxKeys, String &outError)
    {
        const auto *info = project.getProjectInfo();
        const auto temp = (info != nullptr) ? info->getTemperament() : nullptr;
        if (temp == nullptr)
        {
            outMaxKeys = Globals::twelveToneKeyboardSize;
            return true;
        }
        if (temp->getPeriodSize() != Globals::twelveTonePeriodSize)
        {
            outError = "v1 only supports 12-tone equal temperament";
            return false;
        }
        outMaxKeys = temp->getNumKeys();
        return true;
    }

    inline const Clip *resolveTrackClip(const MidiTrackNode *track, const String &clipShortId,
        const AgentIdMap &idMap, String &outError)
    {
        auto *pattern = (track != nullptr) ? track->getPattern() : nullptr;
        if (pattern == nullptr || pattern->getClips().isEmpty())
        {
            outError = "track has no clips";
            return nullptr;
        }

        if (clipShortId.isEmpty())
        {
            return pattern->getClips().getUnchecked(0);
        }

        AgentIdMap::ClipRef ref;
        if (!idMap.resolveClipRef(clipShortId, ref) || ref.trackId != track->getTrackId())
        {
            outError = "clip '" + clipShortId + "' not found on this track";
            return nullptr;
        }

        for (const auto *c : pattern->getClips())
        {
            if (c->getId() == ref.clipId)
            {
                return c;
            }
        }
        outError = "clip '" + clipShortId + "' no longer exists";
        return nullptr;
    }

    inline String resolveInstrumentIdByName(const String &name, bool &outFound, String &outResolvedName)
    {
        outFound = false;
        outResolvedName = {};
        if (!App::isWorkspaceInitialized())
        {
            return {};
        }

        auto &audioCore = App::Workspace().getAudioCore();
        if (name.isNotEmpty())
        {
            for (auto *inst : audioCore.getInstrumentsExceptInternal())
            {
                if (inst->getName().equalsIgnoreCase(name))
                {
                    outFound = true;
                    outResolvedName = inst->getName();
                    return inst->getIdAndHash();
                }
            }
            for (auto *inst : audioCore.getInstrumentsExceptInternal())
            {
                if (inst->getName().containsIgnoreCase(name))
                {
                    outFound = true;
                    outResolvedName = inst->getName();
                    return inst->getIdAndHash();
                }
            }
        }

        if (auto *def = audioCore.getDefaultInstrument())
        {
            outResolvedName = def->getName();
            return def->getIdAndHash();
        }
        return {};
    }

    inline Array<Note> collectNotesInRange(const PianoSequence *seq,
        const Clip &clip, const Range<float> &absBeatRange,
        const PitchRange *pitchFilter = nullptr)
    {
        Array<Note> result;
        if (seq == nullptr)
        {
            return result;
        }
        for (int i = 0; i < seq->size(); ++i)
        {
            if (auto *n = dynamic_cast<Note *>(seq->getUnchecked(i)))
            {
                const float absBeat = clip.getBeat() + n->getBeat();
                const int absKey = clip.getKey() + n->getKey();
                if (absBeat >= absBeatRange.getStart() - 1e-4f &&
                    absBeat < absBeatRange.getEnd() - 1e-4f)
                {
                    if (pitchFilter == nullptr ||
                        (absKey >= pitchFilter->minKey && absKey <= pitchFilter->maxKey))
                    {
                        result.add(*n);
                    }
                }
            }
        }
        return result;
    }

    inline bool collectTargetNotes(const var &targetInput,
        PianoTrackNode *track, const Clip &clip,
        AgentToolContext &ctx, Array<Note> &outNotes, String &outError)
    {
        auto *seq = static_cast<PianoSequence *>(track->getSequence());
        const auto tsMap = ContextBuilder::getTimeSignatureMap(ctx.project);

        if (targetInput.isString() && targetInput.toString().equalsIgnoreCase("selection"))
        {
            if (!ctx.selectionSnapshot.hasSelection ||
                ctx.selectionSnapshot.internalTrackId != track->getTrackId())
            {
                outError = "no selection on track '" + track->getTrackName() + "'";
                return false;
            }
            for (const auto id : ctx.selectionSnapshot.noteIds)
            {
                Note live;
                if (AgentIdMap::findLiveNote(seq, id, live))
                {
                    outNotes.add(live);
                }
            }
            if (outNotes.isEmpty())
            {
                outError = "selected notes no longer exist";
                return false;
            }
            return true;
        }

        if (targetInput.isString() && targetInput.toString().equalsIgnoreCase("all"))
        {
            for (int i = 0; i < seq->size(); ++i)
            {
                if (auto *n = dynamic_cast<Note *>(seq->getUnchecked(i)))
                {
                    outNotes.add(*n);
                }
            }
            return true;
        }

        if (auto *targetObj = targetInput.getDynamicObject())
        {
            if (const auto *ids = targetObj->getProperty("ids").getArray())
            {
                for (const auto &v : *ids)
                {
                    const auto sid = v.toString();
                    AgentIdMap::EventRef ref;
                    if (!ctx.idMap.resolveNoteRef(sid, ref))
                    {
                        outError = "note '" + sid + "' not found; call get_notes first";
                        return false;
                    }
                    if (ref.trackId != track->getTrackId())
                    {
                        outError = "note '" + sid + "' belongs to a different track";
                        return false;
                    }
                    Note live;
                    if (!AgentIdMap::findLiveNote(seq, ref.eventId, live))
                    {
                        outError = "note '" + sid + "' no longer exists; call get_notes first";
                        return false;
                    }
                    outNotes.add(live);
                }
                return true;
            }

            if (targetObj->hasProperty("bars"))
            {
                BarRange br;
                if (!MusicNotation::parseBarRange(targetObj->getProperty("bars").toString(), br, outError))
                {
                    return false;
                }
                outNotes = collectNotesInRange(seq, clip, MusicNotation::barRangeToBeats(br, tsMap));
                return true;
            }
        }

        // If target is a plain bars string like "5-8".
        if (targetInput.isString())
        {
            BarRange br;
            if (MusicNotation::parseBarRange(targetInput.toString(), br, outError))
            {
                outNotes = collectNotesInRange(seq, clip, MusicNotation::barRangeToBeats(br, tsMap));
                return true;
            }
            return false;
        }

        outError = "target must be 'selection', 'all', a bar range string, or {ids: [...]} / {bars: '...'}";
        return false;
    }

    inline bool isNoteCommandWhitelisted(const String &cmdName)
    {
        static const StringArray noteCommands =
        {
            "DeleteEvents", "NewTrackFromSelection", "DuplicateTrack",
            "TransposeUp", "TransposeDown", "TransposeOctaveUp", "TransposeOctaveDown",
            "TransposeFifthUp", "TransposeFifthDown", "TransposeScaleKeyUp", "TransposeScaleKeyDown",
            "AlignToScale", "MakeStaccato", "MakeStaccatissimo", "MakeLegato", "MakeLegatoOverlapping",
            "JoinAdjacent", "CleanupOverlaps", "MelodicInversion", "Retrograde",
            "InvertChordUp", "InvertChordDown",
            "NotesVolumeUp", "NotesVolumeDown", "NotesVolumeRandom", "NotesVolumeFadeOut",
            "Tuplet1", "Tuplet2", "Tuplet3", "Tuplet4", "Tuplet5", "Tuplet6", "Tuplet7", "Tuplet8", "Tuplet9",
            "QuantizeTo1_1", "QuantizeTo1_2", "QuantizeTo1_4", "QuantizeTo1_8", "QuantizeTo1_16", "QuantizeTo1_32",
            "ToggleMuteClips", "ToggleSoloClips", "ToggleMuteModifiers"
        };
        return noteCommands.contains(cmdName);
    }

    inline bool isClipCommandWhitelisted(const String &cmdName)
    {
        static const StringArray clipCommands =
        {
            "DeleteClips", "DuplicateTrack", "InstanceToUniqueTrack",
            "ClipTransposeUp", "ClipTransposeDown", "ClipTransposeOctaveUp", "ClipTransposeOctaveDown",
            "ClipTransposeFifthUp", "ClipTransposeFifthDown",
            "ClipVolumeUp", "ClipVolumeDown",
            "ToggleMuteClips", "ToggleSoloClips", "ToggleMuteModifiers",
            "Retrograde",
            "QuantizeTo1_1", "QuantizeTo1_2", "QuantizeTo1_4", "QuantizeTo1_8", "QuantizeTo1_16", "QuantizeTo1_32",
            "TempoUp1Bpm", "TempoDown1Bpm"
        };
        return clipCommands.contains(cmdName);
    }

    inline bool isProjectCommandWhitelisted(const String &cmdName)
    {
        return cmdName == "ProjectTempoUp1Bpm" || cmdName == "ProjectTempoDown1Bpm";
    }

    // Deduplicate notes by MidiEvent::Id preserving order (required by removeGroup/changeGroup).
    inline Array<Note> deduplicateById(const Array<Note> &input)
    {
        Array<Note> unique;
        HashMap<MidiEvent::Id, bool> seen;
        for (const auto &n : input)
        {
            if (!seen.contains(n.getId()))
            {
                seen.set(n.getId(), true);
                unique.add(n);
            }
        }
        return unique;
    }

    inline String describeBeatSpan(float minBeat, float maxBeat,
        const Array<TimeSignatureSegment> &tsMap)
    {
        const int b1 = MusicNotation::beatToBarBeat(minBeat, tsMap).bar;
        const int b2 = MusicNotation::beatToBarBeat(jmax(minBeat, maxBeat - 1e-3f), tsMap).bar;
        return (b1 == b2) ? ("bar " + String(b1)) : ("bars " + String(b1) + "-" + String(b2));
    }

    // Exact velocity math matching SequencerOperations.cpp (lines 1045-1149).
    inline bool applyVelocityTransform(PianoSequence *seq, const Array<Note> &notes,
        const var &params, String &outSummary, String &outError)
    {
        const auto *obj = params.getDynamicObject();
        const String mode = (obj != nullptr && obj->hasProperty("mode"))
            ? obj->getProperty("mode").toString().toLowerCase()
            : String("delta");

        Array<Note> before = deduplicateById(notes);
        Array<Note> after;

        if (mode == "delta")
        {
            const float delta = (obj != nullptr) ? static_cast<float>(double(obj->getProperty("delta"))) : 0.f;
            if (delta == 0.f)
            {
                outSummary = "velocity unchanged (delta=0)";
                return true;
            }
            for (const auto &n : before)
            {
                after.add(n.withDeltaVelocity(delta));
            }
            outSummary = "adjusted velocity by " + String(delta, 2) + " on " + String(before.size()) + " notes";
        }
        else if (mode == "set")
        {
            const float val = jlimit(0.f, 1.f, (obj != nullptr) ? static_cast<float>(double(obj->getProperty("value"))) : 0.5f);
            for (const auto &n : before)
            {
                after.add(n.withVelocity(val));
            }
            outSummary = "set velocity to " + String(val, 2) + " on " + String(before.size()) + " notes";
        }
        else if (mode == "random")
        {
            const float factor = (obj != nullptr && obj->hasProperty("factor"))
                ? static_cast<float>(double(obj->getProperty("factor"))) : 0.1f;
            Random random(Time::currentTimeMillis());
            for (const auto &n : before)
            {
                const float r = ((random.nextFloat() * 2.f) - 1.f) * factor;
                const float v = n.getVelocity();
                const float deltaV = (r < 0.f) ? (v * r) : ((1.f - v) * r);
                after.add(n.withVelocity(v + deltaV));
            }
            outSummary = "randomized velocity (factor " + String(factor, 2) + ") on " + String(before.size()) + " notes";
        }
        else if (mode == "fade_out")
        {
            const float factor = (obj != nullptr && obj->hasProperty("factor"))
                ? static_cast<float>(double(obj->getProperty("factor"))) : 0.35f;
            float minBeat = FLT_MAX;
            float maxBeat = -FLT_MAX;
            for (const auto &n : before)
            {
                minBeat = jmin(minBeat, n.getBeat());
                maxBeat = jmax(maxBeat, n.getBeat());
            }
            const float span = maxBeat - minBeat;
            if (span <= 0.f)
            {
                outSummary = "fade_out skipped (all notes share the same beat)";
                return true;
            }
            for (const auto &n : before)
            {
                const float localBeat = n.getBeat() - minBeat;
                const float localX = (localBeat / span) + 0.0001f;
                const float mult = 1.f - ((localX / std::sqrt(localX)) * factor);
                after.add(n.withVelocity(n.getVelocity() * mult));
            }
            outSummary = "faded out velocity (factor " + String(factor, 2) + ") on " + String(before.size()) + " notes";
        }
        else
        {
            outError = "unknown velocity mode '" + mode + "' (expected delta, set, random, fade_out)";
            return false;
        }

        seq->changeGroup(before, after, true);
        return true;
    }
}

namespace AgentEngine
{
    void ToolRegistry::registerCoreTools()
    {
        using namespace Detail::CoreTools;

        // 1. get_project
        this->registerTool({
            "get_project",
            "Read full summary of the current project: tracks, clips, instruments, tempo, keys, time signatures, markers, selection.",
            makeSchema({}),
            AgentTool::Kind::Read,
            [](const var &, AgentToolContext &ctx) -> AgentToolResult
            {
                auto details = ContextBuilder::buildProjectDetails(ctx.project, ctx.idMap, &ctx.selectionSnapshot);
                auto summary = ContextBuilder::buildStatusHeader(ctx.project, ctx.idMap, &ctx.selectionSnapshot);
                return AgentToolResult::ok(summary, details);
            }
        });

        // 2. get_notes
        this->registerTool({
            "get_notes",
            "Read notes on a piano track (absolute bar:beat and pitch converted via selected clip). Max 400 notes returned.",
            makeSchema({
                { "track", prop("string", "Track short id (e.g. t1) or name") },
                { "bars", prop("string", "Optional inclusive bar range like '1-8' or '5'") },
                { "clip", prop("string", "Optional clip short id (defaults to first clip)") }
            }, { "track" }),
            AgentTool::Kind::Read,
            [](const var &input, AgentToolContext &ctx) -> AgentToolResult
            {
                String err;
                auto *track = ctx.idMap.findPianoTrackNode(ctx.project, input["track"].toString(), err);
                if (track == nullptr) return AgentToolResult::error(err);

                const auto *clip = resolveTrackClip(track, input["clip"].toString(), ctx.idMap, err);
                if (clip == nullptr) return AgentToolResult::error(err);

                const auto tsMap = ContextBuilder::getTimeSignatureMap(ctx.project);
                auto *seq = static_cast<PianoSequence *>(track->getSequence());

                bool hasRange = input.getDynamicObject()->hasProperty("bars") && input["bars"].toString().isNotEmpty();
                Range<float> beatRange(0.f, FLT_MAX);
                if (hasRange)
                {
                    BarRange br;
                    if (!MusicNotation::parseBarRange(input["bars"].toString(), br, err))
                        return AgentToolResult::error(err);
                    beatRange = MusicNotation::barRangeToBeats(br, tsMap);
                }

                StringArray lines;
                if (clip->hasModifiers())
                {
                    lines.add("[note: clip has modifiers; showing raw source notes]");
                }

                int totalMatched = 0;
                int shown = 0;
                constexpr int maxShown = 400;

                for (int i = 0; i < seq->size(); ++i)
                {
                    if (auto *n = dynamic_cast<Note *>(seq->getUnchecked(i)))
                    {
                        const float absBeat = clip->getBeat() + n->getBeat();
                        if (hasRange && (absBeat < beatRange.getStart() - 1e-4f || absBeat >= beatRange.getEnd() - 1e-4f))
                        {
                            continue;
                        }
                        totalMatched++;
                        if (shown < maxShown)
                        {
                            const String sid = ctx.idMap.getOrAssignNoteId(track->getTrackId(), n->getId());
                            const String pitch = MusicNotation::formatMidiKey(clip->getKey() + n->getKey());
                            const String pos = MusicNotation::formatBeat(absBeat, tsMap);
                            const String dur = MusicNotation::formatDuration(n->getLength());
                            lines.add(sid + " " + pitch + " " + pos + " " + dur + " " + String(n->getVelocity(), 2));
                            shown++;
                        }
                    }
                }

                if (totalMatched > maxShown)
                {
                    lines.add("... (" + String(totalMatched - maxShown) + " more notes omitted)");
                }

                const String clipId = ctx.idMap.getOrAssignClipId(track->getTrackId(), clip->getId());
                const String header = track->getTrackName() + " (" + clipId + "): " + String(totalMatched) + " notes";
                return AgentToolResult::ok(header + (lines.isEmpty() ? "" : "\n" + lines.joinIntoString("\n")));
            }
        });

        // 3. create_track
        this->registerTool({
            "create_track",
            "Create a new empty piano track (no placeholder note).",
            makeSchema({
                { "name", prop("string", "Track name") },
                { "instrument", prop("string", "Optional instrument name") },
                { "at_bar", prop("integer", "Starting bar (default 1)") }
            }, { "name" }),
            AgentTool::Kind::Write,
            [](const var &input, AgentToolContext &ctx) -> AgentToolResult
            {
                const String requestedName = input["name"].toString().trim();
                if (requestedName.isEmpty())
                {
                    return AgentToolResult::error("track name cannot be empty");
                }

                const auto allNames = ctx.project.getAllTrackNames();
                const String finalName = allNames.contains(requestedName)
                    ? SequencerOperations::generateNextNameForNewTrack(requestedName, allNames)
                    : requestedName;

                const String instQuery = input["instrument"].toString().trim();
                bool instFound = false;
                String resolvedInstName;
                const String instId = resolveInstrumentIdByName(instQuery, instFound, resolvedInstName);

                const int atBar = input.getDynamicObject()->hasProperty("at_bar")
                    ? jmax(1, static_cast<int>(input["at_bar"])) : 1;
                const auto tsMap = ContextBuilder::getTimeSignatureMap(ctx.project);
                const float startBeat = MusicNotation::barBeatToBeat({ atBar, 1.f }, tsMap);

                String internalTrackId;
                auto tmpl = SequencerOperations::createEmptyPianoTrackTemplate(
                    finalName, startBeat, instId, internalTrackId);

                ctx.project.getUndoStack()->perform(
                    new PianoTrackInsertAction(ctx.project, &ctx.project, tmpl, finalName));

                auto *created = ctx.project.findTrackById<PianoTrackNode>(internalTrackId);
                if (created == nullptr)
                {
                    return AgentToolResult::error("failed to create piano track");
                }

                const String shortId = ctx.idMap.getOrAssignTrackId(internalTrackId);
                String summary = "created track " + shortId + " '" + finalName + "'";
                if (instQuery.isNotEmpty() && !instFound)
                {
                    summary += " (instrument '" + instQuery + "' not found; using default " + resolvedInstName + ")";
                }
                else if (resolvedInstName.isNotEmpty())
                {
                    summary += " (" + resolvedInstName + ")";
                }

                auto *details = new DynamicObject();
                details->setProperty("id", shortId);
                details->setProperty("name", finalName);
                details->setProperty("instrument", resolvedInstName);
                return AgentToolResult::ok(summary, var(details));
            }
        });

        // 4. update_track
        this->registerTool({
            "update_track",
            "Rename a track or change its instrument.",
            makeSchema({
                { "track", prop("string", "Track short id or name") },
                { "name", prop("string", "Optional new name") },
                { "instrument", prop("string", "Optional new instrument name") }
            }, { "track" }),
            AgentTool::Kind::Write,
            [](const var &input, AgentToolContext &ctx) -> AgentToolResult
            {
                String err;
                auto *track = ctx.idMap.findTrackNode(ctx.project, input["track"].toString(), err);
                if (track == nullptr) return AgentToolResult::error(err);

                StringArray changes;
                auto *obj = input.getDynamicObject();
                if (obj->hasProperty("name"))
                {
                    const String newName = input["name"].toString().trim();
                    if (newName.isNotEmpty() && newName != track->getTrackName())
                    {
                        track->setTrackName(newName, true, sendNotification);
                        changes.add("renamed to '" + newName + "'");
                    }
                }
                if (obj->hasProperty("instrument"))
                {
                    bool found = false;
                    String resolvedName;
                    const String newInstId = resolveInstrumentIdByName(input["instrument"].toString().trim(), found, resolvedName);
                    if (!found)
                    {
                        return AgentToolResult::error("instrument '" + input["instrument"].toString() + "' not found");
                    }
                    if (newInstId != track->getTrackInstrumentId())
                    {
                        track->setTrackInstrumentId(newInstId, true, sendNotification);
                        changes.add("instrument set to " + resolvedName);
                    }
                }

                if (changes.isEmpty())
                {
                    return AgentToolResult::ok("track unchanged");
                }
                return AgentToolResult::ok(changes.joinIntoString(", "));
            }
        });

        // 5. delete_track
        this->registerTool({
            "delete_track",
            "Delete a track (requires confirmation when enabled).",
            makeSchema({
                { "track", prop("string", "Track short id or name") }
            }, { "track" }),
            AgentTool::Kind::Destructive,
            [](const var &input, AgentToolContext &ctx) -> AgentToolResult
            {
                String err;
                auto *track = ctx.idMap.findTrackNode(ctx.project, input["track"].toString(), err);
                if (track == nullptr) return AgentToolResult::error(err);

                const String name = track->getTrackName();
                if (!ctx.requestConfirmation("delete_track", "Delete track '" + name + "'?"))
                {
                    return AgentToolResult::error("cancelled by user");
                }

                ctx.project.removeTrack(*track);
                return AgentToolResult::ok("deleted track '" + name + "'");
            }
        });

        // 6. add_notes
        this->registerTool({
            "add_notes",
            "Batch add notes to a piano track. Each note: {p: 'C4', t: '1:1', d: '1/4', v?: 0.5}. Durations/beats must align to 1/16 beat grid (no true triplets).",
            makeSchema({
                { "track", prop("string", "Track short id or name") },
                { "notes", prop("array", "Array of {p, t, d, v?} objects (max 2000)") },
                { "replace_bars", prop("string", "Optional bar range like '1-4' cleared before inserting") },
                { "clip", prop("string", "Optional clip short id (defaults to first clip)") }
            }, { "track", "notes" }),
            AgentTool::Kind::Write,
            [](const var &input, AgentToolContext &ctx) -> AgentToolResult
            {
                String err;
                int maxKeys = Globals::twelveToneKeyboardSize;
                if (!ensureTwelveTone(ctx.project, maxKeys, err))
                    return AgentToolResult::error(err);

                auto *track = ctx.idMap.findPianoTrackNode(ctx.project, input["track"].toString(), err);
                if (track == nullptr) return AgentToolResult::error(err);

                const auto *clip = resolveTrackClip(track, input["clip"].toString(), ctx.idMap, err);
                if (clip == nullptr) return AgentToolResult::error(err);

                const auto *notesArr = input["notes"].getArray();
                if (notesArr == nullptr) return AgentToolResult::error("'notes' must be an array");
                if (notesArr->size() > 2000) return AgentToolResult::error("too many notes in single call (max 2000)");

                auto *seq = static_cast<PianoSequence *>(track->getSequence());
                const auto tsMap = ContextBuilder::getTimeSignatureMap(ctx.project);

                Array<Note> toInsert;
                HashMap<String, bool> dedupeSet;
                StringArray skipped;
                float minBeat = FLT_MAX, maxBeat = -FLT_MAX;
                int minKey = INT_MAX, maxKey = INT_MIN;

                for (int i = 0; i < notesArr->size(); ++i)
                {
                    const auto &item = notesArr->getReference(i);
                    auto *nObj = item.getDynamicObject();
                    if (nObj == nullptr)
                    {
                        skipped.add("[" + String(i) + "] not an object");
                        continue;
                    }

                    int absKey = 0;
                    if (!MusicNotation::parseNoteName(nObj->getProperty("p").toString(), maxKeys, absKey, err))
                    {
                        skipped.add("[" + String(i) + "] " + err);
                        continue;
                    }

                    BarBeat bb;
                    if (!MusicNotation::parseBarBeat(nObj->getProperty("t").toString(), bb, err))
                    {
                        skipped.add("[" + String(i) + "] " + err);
                        continue;
                    }
                    const float absBeat = MusicNotation::barBeatToBeat(bb, tsMap);

                    float lenBeats = 0.f;
                    if (!MusicNotation::parseDuration(nObj->getProperty("d"), lenBeats, err))
                    {
                        skipped.add("[" + String(i) + "] " + err);
                        continue;
                    }

                    const float vel = nObj->hasProperty("v")
                        ? jlimit(0.f, 1.f, static_cast<float>(double(nObj->getProperty("v"))))
                        : ctx.settings.defaultNoteVelocity;

                    const float relBeat = absBeat - clip->getBeat();
                    const int relKey = jlimit(0, maxKeys - 1, absKey - clip->getKey());

                    const String dupKey = String(relKey) + "@" + String(roundBeat(relBeat), 4);
                    if (dedupeSet.contains(dupKey))
                    {
                        skipped.add("[" + String(i) + "] duplicate pitch+position");
                        continue;
                    }
                    dedupeSet.set(dupKey, true);

                    // Construct safely using withLength/withVelocity (Note ctor doesn't clamp them).
                    toInsert.add(Note(seq, relKey, relBeat, 0.f, 0.f).withLength(lenBeats).withVelocity(vel));

                    minBeat = jmin(minBeat, absBeat);
                    maxBeat = jmax(maxBeat, absBeat + lenBeats);
                    minKey = jmin(minKey, absKey);
                    maxKey = jmax(maxKey, absKey);
                }

                // Clear replace_bars if requested.
                int removedCount = 0;
                const String replaceBars = input["replace_bars"].toString().trim();
                if (replaceBars.isNotEmpty())
                {
                    BarRange br;
                    if (!MusicNotation::parseBarRange(replaceBars, br, err))
                        return AgentToolResult::error(err);

                    auto existing = deduplicateById(
                        collectNotesInRange(seq, *clip, MusicNotation::barRangeToBeats(br, tsMap)));
                    if (!existing.isEmpty())
                    {
                        removedCount = existing.size();
                        seq->removeGroup(existing, true);
                    }
                }

                if (toInsert.isEmpty())
                {
                    if (removedCount > 0)
                    {
                        return AgentToolResult::ok("cleared " + String(removedCount) + " notes; 0 added");
                    }
                    return AgentToolResult::error("no valid notes to add" +
                        (skipped.isEmpty() ? String() : ": " + skipped.joinIntoString("; ")));
                }

                // Snapshot count & short IDs before insertGroup(), which consumes the array.
                const int insertedCount = toInsert.size();
                String firstId, lastId;
                for (int i = 0; i < insertedCount; ++i)
                {
                    const String sid = ctx.idMap.getOrAssignNoteId(track->getTrackId(), toInsert.getReference(i).getId());
                    if (i == 0) firstId = sid;
                    if (i == insertedCount - 1) lastId = sid;
                }

                seq->insertGroup(toInsert, true);

                String summary = "added " + String(insertedCount) + " notes to " + track->getTrackName() +
                    " (" + describeBeatSpan(minBeat, maxBeat, tsMap) + ", " +
                    MusicNotation::formatMidiKey(minKey) + "-" + MusicNotation::formatMidiKey(maxKey) +
                    ", ids " + firstId + (firstId == lastId ? "" : "-" + lastId) + ")";
                if (removedCount > 0) summary += ", replaced " + String(removedCount);
                if (!skipped.isEmpty()) summary += ", skipped " + String(skipped.size());

                return AgentToolResult::ok(summary);
            }
        });

        // 7. remove_notes
        this->registerTool({
            "remove_notes",
            "Remove notes from a piano track by short ids or bar range (with optional pitch_range).",
            makeSchema({
                { "track", prop("string", "Track short id or name") },
                { "ids", prop("array", "Optional note short ids") },
                { "bars", prop("string", "Optional bar range like '5-8'") },
                { "pitch_range", prop("string", "Optional pitch range like 'C3-C5'") },
                { "clip", prop("string", "Optional clip short id") }
            }, { "track" }),
            AgentTool::Kind::Destructive,
            [](const var &input, AgentToolContext &ctx) -> AgentToolResult
            {
                String err;
                int maxKeys = Globals::twelveToneKeyboardSize;
                if (!ensureTwelveTone(ctx.project, maxKeys, err))
                    return AgentToolResult::error(err);

                auto *track = ctx.idMap.findPianoTrackNode(ctx.project, input["track"].toString(), err);
                if (track == nullptr) return AgentToolResult::error(err);

                const auto *clip = resolveTrackClip(track, input["clip"].toString(), ctx.idMap, err);
                if (clip == nullptr) return AgentToolResult::error(err);

                auto *seq = static_cast<PianoSequence *>(track->getSequence());
                const auto tsMap = ContextBuilder::getTimeSignatureMap(ctx.project);
                auto *obj = input.getDynamicObject();
                Array<Note> toRemove;

                if (const auto *ids = obj->getProperty("ids").getArray())
                {
                    for (const auto &v : *ids)
                    {
                        AgentIdMap::EventRef ref;
                        if (!ctx.idMap.resolveNoteRef(v.toString(), ref) || ref.trackId != track->getTrackId())
                        {
                            return AgentToolResult::error("note '" + v.toString() + "' not found on track");
                        }
                        Note live;
                        if (AgentIdMap::findLiveNote(seq, ref.eventId, live))
                        {
                            toRemove.add(live);
                        }
                    }
                }
                else if (obj->hasProperty("bars"))
                {
                    BarRange br;
                    if (!MusicNotation::parseBarRange(obj->getProperty("bars").toString(), br, err))
                        return AgentToolResult::error(err);

                    PitchRange pr { 0, maxKeys - 1 };
                    const bool hasPitch = obj->hasProperty("pitch_range") && obj->getProperty("pitch_range").toString().isNotEmpty();
                    if (hasPitch)
                    {
                        const auto pStr = obj->getProperty("pitch_range").toString().trim();
                        const int dash = pStr.indexOfChar('-');
                        if (dash <= 0) return AgentToolResult::error("invalid pitch_range '" + pStr + "' (expected e.g. 'C3-C5')");
                        if (!MusicNotation::parseNoteName(pStr.substring(0, dash), maxKeys, pr.minKey, err) ||
                            !MusicNotation::parseNoteName(pStr.substring(dash + 1), maxKeys, pr.maxKey, err))
                        {
                            return AgentToolResult::error(err);
                        }
                    }

                    toRemove = collectNotesInRange(seq, *clip,
                        MusicNotation::barRangeToBeats(br, tsMap), hasPitch ? &pr : nullptr);
                }
                else
                {
                    return AgentToolResult::error("provide either 'ids' or 'bars'");
                }

                toRemove = deduplicateById(toRemove);
                if (toRemove.isEmpty())
                {
                    return AgentToolResult::ok("removed 0 notes");
                }

                if (toRemove.size() > ctx.settings.deleteNotesConfirmThreshold)
                {
                    if (!ctx.requestConfirmation("remove_notes",
                        "Delete " + String(toRemove.size()) + " notes from '" + track->getTrackName() + "'?"))
                    {
                        return AgentToolResult::error("cancelled by user");
                    }
                }

                seq->removeGroup(toRemove, true);
                return AgentToolResult::ok("removed " + String(toRemove.size()) + " notes from " + track->getTrackName());
            }
        });

        // 8. modify_notes
        this->registerTool({
            "modify_notes",
            "Modify existing notes by short id. Supports absolute (p, t, d, v) or delta (dp, dt, dd, dv).",
            makeSchema({
                { "track", prop("string", "Track short id or name") },
                { "edits", prop("array", "Array of {id, p?, t?, d?, v?, dp?, dt?, dd?, dv?}") },
                { "clip", prop("string", "Optional clip short id") }
            }, { "track", "edits" }),
            AgentTool::Kind::Write,
            [](const var &input, AgentToolContext &ctx) -> AgentToolResult
            {
                String err;
                int maxKeys = Globals::twelveToneKeyboardSize;
                if (!ensureTwelveTone(ctx.project, maxKeys, err))
                    return AgentToolResult::error(err);

                auto *track = ctx.idMap.findPianoTrackNode(ctx.project, input["track"].toString(), err);
                if (track == nullptr) return AgentToolResult::error(err);

                const auto *clip = resolveTrackClip(track, input["clip"].toString(), ctx.idMap, err);
                if (clip == nullptr) return AgentToolResult::error(err);

                const auto *edits = input["edits"].getArray();
                if (edits == nullptr) return AgentToolResult::error("'edits' must be an array");

                auto *seq = static_cast<PianoSequence *>(track->getSequence());
                const auto tsMap = ContextBuilder::getTimeSignatureMap(ctx.project);

                Array<Note> before, after;
                HashMap<MidiEvent::Id, bool> seenIds;
                StringArray skipped;

                for (int i = 0; i < edits->size(); ++i)
                {
                    auto *eObj = edits->getReference(i).getDynamicObject();
                    if (eObj == nullptr) continue;

                    const String sid = eObj->getProperty("id").toString();
                    AgentIdMap::EventRef ref;
                    if (!ctx.idMap.resolveNoteRef(sid, ref) || ref.trackId != track->getTrackId())
                    {
                        skipped.add(sid + " not found");
                        continue;
                    }
                    if (seenIds.contains(ref.eventId)) continue;

                    Note live;
                    if (!AgentIdMap::findLiveNote(seq, ref.eventId, live))
                    {
                        skipped.add(sid + " deleted");
                        continue;
                    }

                    Note updated = live;
                    if (eObj->hasProperty("p"))
                    {
                        int absKey = 0;
                        if (!MusicNotation::parseNoteName(eObj->getProperty("p").toString(), maxKeys, absKey, err))
                            return AgentToolResult::error(sid + ": " + err);
                        updated = updated.withKey(jlimit(0, maxKeys - 1, absKey - clip->getKey()));
                    }
                    if (eObj->hasProperty("dp"))
                    {
                        const int newKey = jlimit(0, maxKeys - 1, updated.getKey() + static_cast<int>(eObj->getProperty("dp")));
                        updated = updated.withKey(newKey);
                    }
                    if (eObj->hasProperty("t"))
                    {
                        BarBeat bb;
                        if (!MusicNotation::parseBarBeat(eObj->getProperty("t").toString(), bb, err))
                            return AgentToolResult::error(sid + ": " + err);
                        updated = updated.withBeat(MusicNotation::barBeatToBeat(bb, tsMap) - clip->getBeat());
                    }
                    if (eObj->hasProperty("dt"))
                    {
                        updated = updated.withDeltaBeat(static_cast<float>(double(eObj->getProperty("dt"))));
                    }
                    if (eObj->hasProperty("d"))
                    {
                        float len = 0.f;
                        if (!MusicNotation::parseDuration(eObj->getProperty("d"), len, err))
                            return AgentToolResult::error(sid + ": " + err);
                        updated = updated.withLength(len);
                    }
                    if (eObj->hasProperty("dd"))
                    {
                        updated = updated.withDeltaLength(static_cast<float>(double(eObj->getProperty("dd"))));
                    }
                    if (eObj->hasProperty("v"))
                    {
                        updated = updated.withVelocity(static_cast<float>(double(eObj->getProperty("v"))));
                    }
                    if (eObj->hasProperty("dv"))
                    {
                        updated = updated.withDeltaVelocity(static_cast<float>(double(eObj->getProperty("dv"))));
                    }

                    seenIds.set(ref.eventId, true);
                    before.add(live);
                    after.add(updated);
                }

                if (before.isEmpty())
                {
                    return AgentToolResult::error("no valid notes modified" +
                        (skipped.isEmpty() ? String() : ": " + skipped.joinIntoString("; ")));
                }

                seq->changeGroup(before, after, true);
                String summary = "modified " + String(before.size()) + " notes on " + track->getTrackName();
                if (!skipped.isEmpty()) summary += " (skipped " + String(skipped.size()) + ")";
                return AgentToolResult::ok(summary);
            }
        });

        // 9. transform_notes
        this->registerTool({
            "transform_notes",
            "Apply musical transform to notes. Note: 'tuplets' repeats the same note N times within its duration (NOT true rhythmic triplets). 'quantize' uses 4/8/16/32 grid relative to beat 0.",
            makeSchema({
                { "track", prop("string", "Track short id or name") },
                { "target", prop("string", "Target: 'selection', 'all', bars string '5-8', or object {ids:[...]}/{bars:'...'}") },
                { "op", prop("string", "transpose, transpose_in_scale, align_to_scale, quantize, legato, staccato, retrograde, invert_melody, invert_chord, cleanup_overlaps, join_adjacent, tuplets, velocity") },
                { "params", prop("object", "Operation parameters") },
                { "clip", prop("string", "Optional clip short id") }
            }, { "track", "target", "op" }),
            AgentTool::Kind::Write,
            [](const var &input, AgentToolContext &ctx) -> AgentToolResult
            {
                String err;
                auto *track = ctx.idMap.findPianoTrackNode(ctx.project, input["track"].toString(), err);
                if (track == nullptr) return AgentToolResult::error(err);

                const auto *clip = resolveTrackClip(track, input["clip"].toString(), ctx.idMap, err);
                if (clip == nullptr) return AgentToolResult::error(err);

                Array<Note> notes;
                if (!collectTargetNotes(input["target"], track, *clip, ctx, notes, err))
                    return AgentToolResult::error(err);

                notes = deduplicateById(notes);
                if (notes.isEmpty())
                    return AgentToolResult::ok("0 notes matched target");

                const String op = input["op"].toString().trim().toLowerCase();
                const var params = input["params"];
                auto *pObj = params.getDynamicObject();
                auto *seq = static_cast<PianoSequence *>(track->getSequence());
                NoteSubset subset(notes);

                const auto *info = ctx.project.getProjectInfo();
                const auto temp = (info != nullptr) ? info->getTemperament() : nullptr;
                const auto *timeline = ctx.project.getTimeline();
                auto *keySigs = (timeline != nullptr) ? timeline->getKeySignaturesSequence() : nullptr;
                const int periodSize = (temp != nullptr) ? temp->getPeriodSize() : Globals::twelveTonePeriodSize;

                if (op == "transpose")
                {
                    const int semitones = (pObj != nullptr) ? static_cast<int>(pObj->getProperty("semitones")) : 0;
                    SequencerOperations::transposeNotes(subset, semitones, true, false, false);
                    return AgentToolResult::ok("transposed " + String(notes.size()) + " notes by " + String(semitones) + " semitones");
                }
                if (op == "transpose_in_scale" || op == "align_to_scale")
                {
                    const int steps = (op == "align_to_scale") ? 0
                        : ((pObj != nullptr) ? static_cast<int>(pObj->getProperty("steps")) : 0);
                    const Scale::Ptr defaultScale = (temp != nullptr) ? temp->getHighlighting() : nullptr;
                    SequencerOperations::shiftInScaleKeyRelative(subset, *clip, keySigs, defaultScale, steps, true, false);
                    return AgentToolResult::ok(op + " applied to " + String(notes.size()) + " notes");
                }
                if (op == "quantize")
                {
                    float grid = 16.f;
                    if (pObj != nullptr && pObj->hasProperty("grid"))
                    {
                        const auto g = pObj->getProperty("grid");
                        if (g.isString())
                        {
                            const auto gs = g.toString().trim();
                            if (gs == "1/1") grid = 1.f;
                            else if (gs == "1/2") grid = 2.f;
                            else if (gs == "1/4") grid = 4.f;
                            else if (gs == "1/8") grid = 8.f;
                            else if (gs == "1/16") grid = 16.f;
                            else if (gs == "1/32") grid = 32.f;
                            else grid = static_cast<float>(gs.getIntValue());
                        }
                        else
                        {
                            grid = static_cast<float>(double(g));
                        }
                    }
                    if (grid <= 0.f) return AgentToolResult::error("invalid quantize grid");
                    SequencerOperations::quantize(subset, grid, true, false);
                    return AgentToolResult::ok("quantized " + String(notes.size()) + " notes to 1/" + String(int(grid)));
                }
                if (op == "legato")
                {
                    const float overlap = (pObj != nullptr && pObj->hasProperty("overlap"))
                        ? static_cast<float>(double(pObj->getProperty("overlap"))) : 0.f;
                    SequencerOperations::makeLegato(subset, overlap, true, false);
                    return AgentToolResult::ok("made " + String(notes.size()) + " notes legato");
                }
                if (op == "staccato")
                {
                    const float len = (pObj != nullptr && pObj->hasProperty("length"))
                        ? static_cast<float>(double(pObj->getProperty("length"))) : (Globals::minNoteLength * 2.f);
                    SequencerOperations::makeStaccato(subset, len, true, false);
                    return AgentToolResult::ok("made " + String(notes.size()) + " notes staccato");
                }
                if (op == "retrograde")
                {
                    SequencerOperations::retrograde(subset, true, false);
                    return AgentToolResult::ok("retrograded " + String(notes.size()) + " notes");
                }
                if (op == "invert_melody")
                {
                    SequencerOperations::melodicInversion(subset, true, false);
                    return AgentToolResult::ok("inverted melody for " + String(notes.size()) + " notes");
                }
                if (op == "invert_chord")
                {
                    const String dir = (pObj != nullptr) ? pObj->getProperty("direction").toString().toLowerCase() : String("up");
                    const int delta = (dir == "down") ? -periodSize : periodSize;
                    SequencerOperations::invertChord(subset, delta, true, false);
                    return AgentToolResult::ok("inverted chord " + dir + " on " + String(notes.size()) + " notes");
                }
                if (op == "cleanup_overlaps")
                {
                    SequencerOperations::cleanupOverlaps(subset, true, false);
                    return AgentToolResult::ok("cleaned overlaps on " + String(notes.size()) + " notes");
                }
                if (op == "join_adjacent")
                {
                    SequencerOperations::joinAdjacent(subset, true, false);
                    return AgentToolResult::ok("joined adjacent notes");
                }
                if (op == "tuplets")
                {
                    const int n = (pObj != nullptr) ? static_cast<int>(pObj->getProperty("n")) : 1;
                    if (n < 1 || n > 9) return AgentToolResult::error("tuplets n must be between 1 and 9");
                    SequencerOperations::applyTuplets(subset, static_cast<Note::Tuplet>(n), true, false);
                    return AgentToolResult::ok("applied repeated tuplet x" + String(n) + " on " + String(notes.size()) + " notes");
                }
                if (op == "velocity")
                {
                    String summary;
                    if (!applyVelocityTransform(seq, notes, params, summary, err))
                        return AgentToolResult::error(err);
                    return AgentToolResult::ok(summary);
                }

                return AgentToolResult::error("unknown transform op '" + op + "'");
            }
        });

        // 10. set_tempo
        this->registerTool({
            "set_tempo",
            "Set a single constant tempo for the entire project (16-240 BPM). Overwrites existing tempo changes.",
            makeSchema({
                { "bpm", prop("integer", "Tempo in BPM (16-240)") }
            }, { "bpm" }),
            AgentTool::Kind::Write,
            [](const var &input, AgentToolContext &ctx) -> AgentToolResult
            {
                const int bpm = static_cast<int>(input["bpm"]);
                if (bpm < 16 || bpm > 240)
                {
                    return AgentToolResult::error("bpm must be between 16 and 240");
                }
                SequencerOperations::setOneTempoForProject(ctx.project, bpm, false);
                return AgentToolResult::ok("set project tempo to " + String(bpm) + " BPM");
            }
        });

        // 11. set_key
        this->registerTool({
            "set_key",
            "Insert or replace a key signature at a bar (maps major->Ionian, minor->Aeolian).",
            makeSchema({
                { "bar", prop("integer", "Bar number (>= 1)") },
                { "root", prop("string", "Root note name like 'C', 'F#', 'Bb'") },
                { "scale", prop("string", "Scale name or alias like 'major', 'minor', 'Dorian'") }
            }, { "bar", "root", "scale" }),
            AgentTool::Kind::Write,
            [](const var &input, AgentToolContext &ctx) -> AgentToolResult
            {
                String err;
                const int bar = static_cast<int>(input["bar"]);
                if (bar < 1) return AgentToolResult::error("bar must be >= 1");

                int rootKey = 0;
                const String rootStr = input["root"].toString().trim();
                if (!MusicNotation::parsePitchClass(rootStr, rootKey, err))
                    return AgentToolResult::error(err);

                const auto *info = ctx.project.getProjectInfo();
                const auto temp = (info != nullptr) ? info->getTemperament() : nullptr;
                const int periodSize = (temp != nullptr) ? temp->getPeriodSize() : Globals::twelveTonePeriodSize;
                const auto availableScales = App::Config().getScales()->getAll();
                const auto scale = MusicNotation::findScaleByName(input["scale"].toString(), periodSize, availableScales);
                if (scale == nullptr)
                {
                    return AgentToolResult::error("scale '" + input["scale"].toString() + "' not found for current temperament");
                }

                const auto tsMap = ContextBuilder::getTimeSignatureMap(ctx.project);
                const float beat = MusicNotation::barBeatToBeat({ bar, 1.f }, tsMap);
                auto *ksSeq = ctx.project.getTimeline()->getKeySignaturesSequence();

                // Replace if an event already exists on the exact same beat.
                for (int i = 0; i < ksSeq->size(); ++i)
                {
                    if (auto *ev = dynamic_cast<KeySignatureEvent *>(ksSeq->getUnchecked(i)))
                    {
                        if (std::abs(ev->getBeat() - beat) <= 1e-4f)
                        {
                            ksSeq->change(*ev, ev->withRootKey(rootKey, rootStr).withScale(scale), true);
                            return AgentToolResult::ok("updated key at bar " + String(bar) + " to " + rootStr + " " + scale->getUnlocalizedName());
                        }
                    }
                }

                auto newEv = KeySignatureEvent(ksSeq, scale, beat, rootKey, rootStr).withNewId();
                ksSeq->insert(newEv, true);
                const String sid = ctx.idMap.getOrAssignKeySignatureId(newEv.getId());
                return AgentToolResult::ok("set key " + sid + " at bar " + String(bar) + " to " + rootStr + " " + scale->getUnlocalizedName());
            }
        });

        // 12. set_time_signature
        this->registerTool({
            "set_time_signature",
            "Insert or replace a time signature at a bar.",
            makeSchema({
                { "bar", prop("integer", "Bar number (>= 1)") },
                { "numerator", prop("integer", "Beats per bar (1-32)") },
                { "denominator", prop("integer", "Note value (1, 2, 4, 8, 16, 32)") }
            }, { "bar", "numerator", "denominator" }),
            AgentTool::Kind::Write,
            [](const var &input, AgentToolContext &ctx) -> AgentToolResult
            {
                const int bar = static_cast<int>(input["bar"]);
                const int num = static_cast<int>(input["numerator"]);
                const int den = static_cast<int>(input["denominator"]);
                if (bar < 1) return AgentToolResult::error("bar must be >= 1");
                if (num < 1 || num > 32) return AgentToolResult::error("numerator must be 1-32");
                if (den != 1 && den != 2 && den != 4 && den != 8 && den != 16 && den != 32)
                    return AgentToolResult::error("denominator must be a power of 2 (1, 2, 4, 8, 16, 32)");

                const auto tsMap = ContextBuilder::getTimeSignatureMap(ctx.project);
                const float beat = MusicNotation::barBeatToBeat({ bar, 1.f }, tsMap);
                auto *tsSeq = ctx.project.getTimeline()->getTimeSignaturesSequence();

                for (int i = 0; i < tsSeq->size(); ++i)
                {
                    if (auto *ev = dynamic_cast<TimeSignatureEvent *>(tsSeq->getUnchecked(i)))
                    {
                        if (std::abs(ev->getBeat() - beat) <= 1e-4f)
                        {
                            tsSeq->change(*ev, ev->withNumerator(num).withDenominator(den), true);
                            return AgentToolResult::ok("updated time signature at bar " + String(bar) + " to " +
                                String(num) + "/" + String(den) + " (subsequent bar numbering changed)");
                        }
                    }
                }

                auto newEv = TimeSignatureEvent(tsSeq, beat, num, den).withNewId();
                tsSeq->insert(newEv, true);
                const String sid = ctx.idMap.getOrAssignTimeSignatureId(newEv.getId());
                return AgentToolResult::ok("set time signature " + sid + " at bar " + String(bar) + " to " +
                    String(num) + "/" + String(den) + " (subsequent bar numbering changed)");
            }
        });

        // 13. add_marker
        this->registerTool({
            "add_marker",
            "Add a section marker / annotation on the timeline.",
            makeSchema({
                { "bar", prop("integer", "Bar number (>= 1)") },
                { "text", prop("string", "Marker text (e.g. 'Verse', 'Chorus')") }
            }, { "bar", "text" }),
            AgentTool::Kind::Write,
            [](const var &input, AgentToolContext &ctx) -> AgentToolResult
            {
                const int bar = static_cast<int>(input["bar"]);
                const String text = input["text"].toString().trim();
                if (bar < 1) return AgentToolResult::error("bar must be >= 1");
                if (text.isEmpty()) return AgentToolResult::error("marker text cannot be empty");

                const auto tsMap = ContextBuilder::getTimeSignatureMap(ctx.project);
                const float beat = MusicNotation::barBeatToBeat({ bar, 1.f }, tsMap);
                auto *anSeq = ctx.project.getTimeline()->getAnnotationsSequence();

                auto newEv = AnnotationEvent(anSeq, beat, text).withNewId();
                anSeq->insert(newEv, true);
                const String sid = ctx.idMap.getOrAssignMarkerId(newEv.getId());
                return AgentToolResult::ok("added marker " + sid + " '" + text + "' at bar " + String(bar));
            }
        });

        // 14. edit_timeline_event (M3)
        this->registerTool({
            "edit_timeline_event",
            "Modify, move, or remove an existing key signature, time signature, or marker.",
            makeSchema({
                { "type", prop("string", "'key', 'time', or 'marker'") },
                { "id", prop("string", "Optional short event id (k1, s1, m1)") },
                { "bar", prop("integer", "Optional bar number if id not provided") },
                { "move_to_bar", prop("integer", "Optional new bar") },
                { "remove", prop("boolean", "If true, removes the event") },
                { "root", prop("string", "New root (for type='key')") },
                { "scale", prop("string", "New scale (for type='key')") },
                { "numerator", prop("integer", "New numerator (for type='time')") },
                { "denominator", prop("integer", "New denominator (for type='time')") },
                { "text", prop("string", "New text (for type='marker')") }
            }, { "type" }),
            AgentTool::Kind::Write,
            [](const var &input, AgentToolContext &ctx) -> AgentToolResult
            {
                String err;
                const String type = input["type"].toString().trim().toLowerCase();
                auto *obj = input.getDynamicObject();
                const auto tsMap = ContextBuilder::getTimeSignatureMap(ctx.project);
                const bool shouldRemove = obj->hasProperty("remove") && bool(obj->getProperty("remove"));

                const auto findBeatByBar = [&tsMap](int bar) {
                    return MusicNotation::barBeatToBeat({ jmax(1, bar), 1.f }, tsMap);
                };

                if (type == "key")
                {
                    auto *seq = ctx.project.getTimeline()->getKeySignaturesSequence();
                    KeySignatureEvent found;
                    bool ok = false;
                    if (obj->hasProperty("id"))
                    {
                        MidiEvent::Id evId = 0;
                        if (ctx.idMap.resolveKeySignatureId(obj->getProperty("id").toString(), evId))
                        {
                            const MidiEvent *raw = nullptr;
                            if (AgentIdMap::findLiveEventById(seq, evId, raw))
                            {
                                found = *static_cast<const KeySignatureEvent *>(raw);
                                ok = true;
                            }
                        }
                    }
                    else if (obj->hasProperty("bar"))
                    {
                        const float b = findBeatByBar(int(obj->getProperty("bar")));
                        for (int i = 0; i < seq->size(); ++i)
                        {
                            if (auto *ev = dynamic_cast<KeySignatureEvent *>(seq->getUnchecked(i)))
                            {
                                if (std::abs(ev->getBeat() - b) <= 1e-4f) { found = *ev; ok = true; break; }
                            }
                        }
                    }
                    if (!ok) return AgentToolResult::error("key signature event not found");

                    if (shouldRemove)
                    {
                        seq->remove(found, true);
                        return AgentToolResult::ok("removed key signature");
                    }

                    KeySignatureEvent updated = found;
                    if (obj->hasProperty("move_to_bar"))
                        updated = updated.withBeat(findBeatByBar(int(obj->getProperty("move_to_bar"))));
                    if (obj->hasProperty("root"))
                    {
                        int rk = 0;
                        const String rs = obj->getProperty("root").toString().trim();
                        if (!MusicNotation::parsePitchClass(rs, rk, err)) return AgentToolResult::error(err);
                        updated = updated.withRootKey(rk, rs);
                    }
                    if (obj->hasProperty("scale"))
                    {
                        const auto *info = ctx.project.getProjectInfo();
                        const int p = (info && info->getTemperament()) ? info->getTemperament()->getPeriodSize() : 12;
                        const auto sc = MusicNotation::findScaleByName(obj->getProperty("scale").toString(), p, App::Config().getScales()->getAll());
                        if (sc == nullptr) return AgentToolResult::error("scale not found");
                        updated = updated.withScale(sc);
                    }
                    seq->change(found, updated, true);
                    return AgentToolResult::ok("updated key signature");
                }

                if (type == "time")
                {
                    auto *seq = ctx.project.getTimeline()->getTimeSignaturesSequence();
                    TimeSignatureEvent found;
                    bool ok = false;
                    if (obj->hasProperty("id"))
                    {
                        MidiEvent::Id evId = 0;
                        if (ctx.idMap.resolveTimeSignatureId(obj->getProperty("id").toString(), evId))
                        {
                            const MidiEvent *raw = nullptr;
                            if (AgentIdMap::findLiveEventById(seq, evId, raw))
                            {
                                found = *static_cast<const TimeSignatureEvent *>(raw);
                                ok = true;
                            }
                        }
                    }
                    else if (obj->hasProperty("bar"))
                    {
                        const float b = findBeatByBar(int(obj->getProperty("bar")));
                        for (int i = 0; i < seq->size(); ++i)
                        {
                            if (auto *ev = dynamic_cast<TimeSignatureEvent *>(seq->getUnchecked(i)))
                            {
                                if (std::abs(ev->getBeat() - b) <= 1e-4f) { found = *ev; ok = true; break; }
                            }
                        }
                    }
                    if (!ok) return AgentToolResult::error("time signature event not found");

                    if (shouldRemove)
                    {
                        seq->remove(found, true);
                        return AgentToolResult::ok("removed time signature (subsequent bars default to 4/4 if first)");
                    }

                    TimeSignatureEvent updated = found;
                    if (obj->hasProperty("move_to_bar"))
                        updated = updated.withBeat(findBeatByBar(int(obj->getProperty("move_to_bar"))));
                    if (obj->hasProperty("numerator"))
                        updated = updated.withNumerator(jlimit(1, 32, int(obj->getProperty("numerator"))));
                    if (obj->hasProperty("denominator"))
                        updated = updated.withDenominator(int(obj->getProperty("denominator")));
                    seq->change(found, updated, true);
                    return AgentToolResult::ok("updated time signature");
                }

                if (type == "marker")
                {
                    auto *seq = ctx.project.getTimeline()->getAnnotationsSequence();
                    AnnotationEvent found;
                    bool ok = false;
                    if (obj->hasProperty("id"))
                    {
                        MidiEvent::Id evId = 0;
                        if (ctx.idMap.resolveMarkerId(obj->getProperty("id").toString(), evId))
                        {
                            const MidiEvent *raw = nullptr;
                            if (AgentIdMap::findLiveEventById(seq, evId, raw))
                            {
                                found = *static_cast<const AnnotationEvent *>(raw);
                                ok = true;
                            }
                        }
                    }
                    else if (obj->hasProperty("bar"))
                    {
                        const float b = findBeatByBar(int(obj->getProperty("bar")));
                        for (int i = 0; i < seq->size(); ++i)
                        {
                            if (auto *ev = dynamic_cast<AnnotationEvent *>(seq->getUnchecked(i)))
                            {
                                if (std::abs(ev->getBeat() - b) <= 1e-4f) { found = *ev; ok = true; break; }
                            }
                        }
                    }
                    if (!ok) return AgentToolResult::error("marker event not found");

                    if (shouldRemove)
                    {
                        seq->remove(found, true);
                        return AgentToolResult::ok("removed marker");
                    }

                    AnnotationEvent updated = found;
                    if (obj->hasProperty("move_to_bar"))
                        updated = updated.withBeat(findBeatByBar(int(obj->getProperty("move_to_bar"))));
                    if (obj->hasProperty("text"))
                        updated = updated.withDescription(obj->getProperty("text").toString());
                    seq->change(found, updated, true);
                    return AgentToolResult::ok("updated marker");
                }

                return AgentToolResult::error("unknown event type '" + type + "' (expected key, time, marker)");
            }
        });

        // 15. copy_bars
        this->registerTool({
            "copy_bars",
            "Copy notes in a bar range to a destination bar across one, many, or all piano tracks.",
            makeSchema({
                { "tracks", prop("array", "Optional array of track short ids/names (defaults to all piano tracks)") },
                { "from", prop("string", "Source bar range, e.g. '1-8'") },
                { "to_bar", prop("integer", "Destination start bar") },
                { "times", prop("integer", "Number of repetitions (default 1)") },
                { "replace", prop("boolean", "If true, clears existing notes in destination range first") }
            }, { "from", "to_bar" }),
            AgentTool::Kind::Write,
            [](const var &input, AgentToolContext &ctx) -> AgentToolResult
            {
                String err;
                BarRange fromRange;
                if (!MusicNotation::parseBarRange(input["from"].toString(), fromRange, err))
                    return AgentToolResult::error(err);

                const int toBar = static_cast<int>(input["to_bar"]);
                const int times = input.getDynamicObject()->hasProperty("times")
                    ? jmax(1, static_cast<int>(input["times"])) : 1;
                const bool replace = bool(input["replace"]);
                if (toBar < 1) return AgentToolResult::error("to_bar must be >= 1");

                const auto tsMap = ContextBuilder::getTimeSignatureMap(ctx.project);
                const auto srcBeats = MusicNotation::barRangeToBeats(fromRange, tsMap);
                const float spanBeats = srcBeats.getLength();
                const float dstStartBeat = MusicNotation::barBeatToBeat({ toBar, 1.f }, tsMap);

                Array<PianoTrackNode *> tracks;
                if (const auto *trackArr = input["tracks"].getArray())
                {
                    for (const auto &tv : *trackArr)
                    {
                        auto *pt = ctx.idMap.findPianoTrackNode(ctx.project, tv.toString(), err);
                        if (pt == nullptr) return AgentToolResult::error(err);
                        tracks.addIfNotAlreadyThere(pt);
                    }
                }
                else
                {
                    tracks = ctx.project.findChildrenOfType<PianoTrackNode>();
                }

                int totalCopied = 0;
                for (auto *track : tracks)
                {
                    if (track->getPattern() == nullptr || track->getPattern()->getClips().isEmpty())
                        continue;

                    const auto &clip = *track->getPattern()->getClips().getUnchecked(0);
                    auto *seq = static_cast<PianoSequence *>(track->getSequence());
                    const auto srcNotes = collectNotesInRange(seq, clip, srcBeats);
                    if (srcNotes.isEmpty()) continue;

                    if (replace)
                    {
                        const Range<float> dstRange(dstStartBeat, dstStartBeat + spanBeats * static_cast<float>(times));
                        auto existing = deduplicateById(collectNotesInRange(seq, clip, dstRange));
                        if (!existing.isEmpty())
                        {
                            seq->removeGroup(existing, true);
                        }
                    }

                    Array<Note> copies;
                    for (int rep = 0; rep < times; ++rep)
                    {
                        const float delta = (dstStartBeat + spanBeats * static_cast<float>(rep)) - srcBeats.getStart();
                        for (const auto &n : srcNotes)
                        {
                            copies.add(n.withDeltaBeat(delta).withNewId());
                        }
                    }
                    totalCopied += copies.size();
                    seq->insertGroup(copies, true);
                }

                return AgentToolResult::ok("copied " + String(totalCopied) + " notes from bars " +
                    input["from"].toString() + " to bar " + String(toBar) +
                    (times > 1 ? (" x" + String(times)) : String()));
            }
        });

        // 16. play
        this->registerTool({
            "play",
            "Start playback of the project or a specific bar range.",
            makeSchema({
                { "bars", prop("string", "Optional bar range like '1-4'") },
                { "loop", prop("boolean", "Loop the fragment (default false)") }
            }),
            AgentTool::Kind::Playback,
            [](const var &input, AgentToolContext &ctx) -> AgentToolResult
            {
                auto &transport = ctx.project.getTransport();
                if (transport.isRendering())
                {
                    return AgentToolResult::error("cannot play while rendering");
                }

                const String barsStr = input["bars"].toString().trim();
                if (barsStr.isNotEmpty())
                {
                    BarRange br;
                    String err;
                    if (!MusicNotation::parseBarRange(barsStr, br, err))
                        return AgentToolResult::error(err);
                    const auto tsMap = ContextBuilder::getTimeSignatureMap(ctx.project);
                    const auto range = MusicNotation::barRangeToBeats(br, tsMap);
                    const bool loop = bool(input["loop"]);
                    transport.startPlaybackFragment(range.getStart(), range.getEnd(), loop);
                    ctx.visualDriver.followPlayhead(ctx.project);
                    return AgentToolResult::ok("playing bars " + barsStr + (loop ? " (loop)" : ""));
                }

                transport.startPlayback();
                ctx.visualDriver.followPlayhead(ctx.project);
                return AgentToolResult::ok("playback started");
            }
        });

        // 17. stop
        this->registerTool({
            "stop",
            "Stop playback.",
            makeSchema({}),
            AgentTool::Kind::Playback,
            [](const var &, AgentToolContext &ctx) -> AgentToolResult
            {
                ctx.project.getTransport().stopPlayback();
                return AgentToolResult::ok("playback stopped");
            }
        });

        // 18. set_loop (M3)
        this->registerTool({
            "set_loop",
            "Enable a playback loop over a bar range or disable looping.",
            makeSchema({
                { "bars", prop("string", "Bar range like '5-8'") },
                { "off", prop("boolean", "If true, disables loop") }
            }),
            AgentTool::Kind::Playback,
            [](const var &input, AgentToolContext &ctx) -> AgentToolResult
            {
                auto &transport = ctx.project.getTransport();
                if (bool(input["off"]))
                {
                    transport.disablePlaybackLoop();
                    return AgentToolResult::ok("loop disabled");
                }

                BarRange br;
                String err;
                if (!MusicNotation::parseBarRange(input["bars"].toString(), br, err))
                    return AgentToolResult::error(err);

                const auto tsMap = ContextBuilder::getTimeSignatureMap(ctx.project);
                const auto range = MusicNotation::barRangeToBeats(br, tsMap);
                transport.setPlaybackLoop(range.getStart(), range.getEnd());
                return AgentToolResult::ok("loop set to bars " + input["bars"].toString());
            }
        });

        // 19. render_audio (M3) - initiates range rendering without blocking the message thread.
        // Callers (future worker thread) wait with AudioExporter::waitAndFinishRender().
        this->registerTool({
            "render_audio",
            "Start offline audio rendering of a bar range to a temporary file for analysis/listening. Does not block the message thread.",
            makeSchema({
                { "bars", prop("string", "Bar range to render like '1-8'") },
                { "reason", prop("string", "Optional note describing what to listen for") }
            }),
            AgentTool::Kind::Read,
            [](const var &input, AgentToolContext &ctx) -> AgentToolResult
            {
                const auto tsMap = ContextBuilder::getTimeSignatureMap(ctx.project);
                BarRange br;
                String err;
                const String barsStr = input["bars"].toString().trim();
                if (barsStr.isNotEmpty())
                {
                    if (!MusicNotation::parseBarRange(barsStr, br, err))
                        return AgentToolResult::error(err);
                }
                else
                {
                    const auto projRange = ctx.project.getProjectBeatRange();
                    br.startBar = 1;
                    br.endBar = jmax(1, MusicNotation::beatToBarBeat(jmax(0.f, projRange.getEnd() - 1e-3f), tsMap).bar);
                }

                const auto beats = MusicNotation::barRangeToBeats(br, tsMap);
                const File tempDir = ctx.settings.tempAudioDir.exists()
                    ? ctx.settings.tempAudioDir
                    : File::getSpecialLocation(File::tempDirectory).getChildFile("Helio/agent-audio");
                const String stamp = String(Time::currentTimeMillis());
                const File rawWav = tempDir.getChildFile("render-raw-" + stamp + ".wav");
                const File finalFile = tempDir.getChildFile("render-" + stamp + AudioExporter::getFileExtension(ctx.settings.audioOptions.format));

                bool truncated = false;
                float actualEndBeat = beats.getEnd();
                if (!AudioExporter::beginRenderRange(ctx.project, beats.getStart(), beats.getEnd(),
                    rawWav, ctx.settings.audioOptions, truncated, actualEndBeat, err))
                {
                    return AgentToolResult::error(err);
                }

                auto *details = new DynamicObject();
                details->setProperty("raw_wav_path", rawWav.getFullPathName());
                details->setProperty("output_path", finalFile.getFullPathName());
                details->setProperty("start_bar", br.startBar);
                details->setProperty("end_bar", br.endBar);
                details->setProperty("start_beat", beats.getStart());
                details->setProperty("end_beat", actualEndBeat);
                details->setProperty("truncated", truncated);
                details->setProperty("reason", input["reason"].toString());
                details->setProperty("status", "rendering");

                return AgentToolResult::ok("started rendering bars " + String(br.startBar) + "-" + String(br.endBar) +
                    (truncated ? " (truncated to max duration)" : ""), var(details));
            }
        });

        // 20. update_plan
        this->registerTool({
            "update_plan",
            "Update the task plan checklist shown to the user.",
            makeSchema({
                { "items", prop("array", "Array of {text, status} where status is pending/in_progress/done") }
            }, { "items" }),
            AgentTool::Kind::UiOnly,
            [](const var &input, AgentToolContext &ctx) -> AgentToolResult
            {
                Array<PlanItem> items;
                if (const auto *arr = input["items"].getArray())
                {
                    for (const auto &v : *arr)
                    {
                        if (auto *o = v.getDynamicObject())
                        {
                            items.add({ o->getProperty("text").toString(), o->getProperty("status").toString() });
                        }
                    }
                }
                if (ctx.planUpdateHandler)
                {
                    ctx.planUpdateHandler(items);
                }
                return AgentToolResult::ok("plan updated (" + String(items.size()) + " items)");
            }
        });

        // 21. run_command
        this->registerTool({
            "run_command",
            "Execute a whitelisted non-modal Helio CommandIDs command synchronously against target notes, clips, or project.",
            makeSchema({
                { "command", prop("string", "Whitelisted CommandIDs name (e.g. 'ClipTransposeOctaveUp')") },
                { "target", prop("object", "Target: {track, ids?/bars?/all?} for notes, {clips:[...]}/{tracks:[...], bars?} for clips, or {} for project") }
            }, { "command" }),
            AgentTool::Kind::Write,
            [](const var &input, AgentToolContext &ctx) -> AgentToolResult
            {
                const String cmdName = input["command"].toString().trim();
                const int cmdId = CommandIDs::getIdForName(cmdName);
                if (cmdId == 0)
                {
                    return AgentToolResult::error("unknown command '" + cmdName + "'");
                }

                const bool inNote = isNoteCommandWhitelisted(cmdName);
                const bool inClip = isClipCommandWhitelisted(cmdName);
                const bool inProj = isProjectCommandWhitelisted(cmdName);
                if (!inNote && !inClip && !inProj)
                {
                    return AgentToolResult::error("command '" + cmdName + "' is not in the allowed whitelist");
                }

                if (!App::isWorkspaceInitialized())
                {
                    return AgentToolResult::error("run_command requires an initialized UI workspace");
                }

                auto *targetObj = input["target"].getDynamicObject();
                const bool wantsNoteTarget = (targetObj != nullptr && targetObj->hasProperty("track"));
                const bool wantsClipTarget = (targetObj != nullptr && (targetObj->hasProperty("clips") || targetObj->hasProperty("tracks")));

                String err;
                if (inNote && wantsNoteTarget)
                {
                    auto *track = ctx.idMap.findPianoTrackNode(ctx.project, targetObj->getProperty("track").toString(), err);
                    if (track == nullptr) return AgentToolResult::error(err);
                    const auto *clip = resolveTrackClip(track, {}, ctx.idMap, err);
                    if (clip == nullptr) return AgentToolResult::error(err);

                    ctx.project.setEditableScope(*clip, false);
                    auto *pr = dynamic_cast<PianoRoll *>(ctx.project.getLastFocusedRoll());
                    if (pr == nullptr) return AgentToolResult::error("PianoRoll is not available");

                    Array<Note> notes;
                    if (bool(targetObj->getProperty("all")))
                    {
                        auto *seq = static_cast<PianoSequence *>(track->getSequence());
                        for (int i = 0; i < seq->size(); ++i)
                        {
                            if (auto *n = dynamic_cast<Note *>(seq->getUnchecked(i)))
                            {
                                notes.add(*n);
                            }
                        }
                        pr->selectEvents(notes, true);
                    }
                    else if (!collectTargetNotes(input["target"], track, *clip, ctx, notes, err))
                    {
                        return AgentToolResult::error(err);
                    }
                    else
                    {
                        pr->selectEvents(notes, true);
                    }

                    if (!pr->canHandleCommand(cmdId))
                    {
                        return AgentToolResult::error("command '" + cmdName + "' is not currently available for this selection");
                    }

                    pr->handleCommandMessage(cmdId);
                    return AgentToolResult::ok("executed '" + cmdName + "' on " + track->getTrackName());
                }

                if (inClip && wantsClipTarget)
                {
                    ctx.project.selectFirstChildOfType<PatternEditorNode>();
                    auto *patRoll = dynamic_cast<PatternRoll *>(ctx.project.getLastFocusedRoll());
                    if (patRoll == nullptr) return AgentToolResult::error("PatternRoll is not available");

                    Array<Clip> clipsToSelect;
                    if (const auto *clipIds = targetObj->getProperty("clips").getArray())
                    {
                        for (const auto &cv : *clipIds)
                        {
                            AgentIdMap::ClipRef ref;
                            if (!ctx.idMap.resolveClipRef(cv.toString(), ref))
                                return AgentToolResult::error("clip '" + cv.toString() + "' not found");
                            auto *t = ctx.project.findTrackById<MidiTrackNode>(ref.trackId);
                            Clip live;
                            if (!AgentIdMap::findLiveClip(t, ref.clipId, live))
                                return AgentToolResult::error("clip '" + cv.toString() + "' no longer exists");
                            clipsToSelect.add(live);
                        }
                    }
                    else if (const auto *trackIds = targetObj->getProperty("tracks").getArray())
                    {
                        for (const auto &tv : *trackIds)
                        {
                            auto *t = ctx.idMap.findTrackNode(ctx.project, tv.toString(), err);
                            if (t == nullptr) return AgentToolResult::error(err);
                            if (t->getPattern() != nullptr)
                            {
                                for (const auto *c : t->getPattern()->getClips())
                                {
                                    clipsToSelect.add(*c);
                                }
                            }
                        }
                    }

                    patRoll->selectClips(clipsToSelect, true);
                    if (!patRoll->canHandleCommand(cmdId))
                    {
                        return AgentToolResult::error("command '" + cmdName + "' is not currently available for selected clips");
                    }

                    patRoll->handleCommandMessage(cmdId);
                    return AgentToolResult::ok("executed '" + cmdName + "' on " + String(clipsToSelect.size()) + " clips");
                }

                if (inProj)
                {
                    auto *roll = ctx.project.getLastFocusedRoll();
                    if (roll == nullptr) return AgentToolResult::error("no active roll to dispatch project command");
                    if (!roll->canHandleCommand(cmdId))
                        return AgentToolResult::error("command '" + cmdName + "' is not currently available");
                    roll->handleCommandMessage(cmdId);
                    return AgentToolResult::ok("executed '" + cmdName + "'");
                }

                return AgentToolResult::error("target shape does not match command '" + cmdName + "'");
            }
        });
    }
}
