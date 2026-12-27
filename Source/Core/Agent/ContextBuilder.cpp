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
#include "ContextBuilder.h"
#include "ProjectNode.h"
#include "ProjectMetadata.h"
#include "ProjectTimeline.h"
#include "MidiTrackNode.h"
#include "PianoTrackNode.h"
#include "AutomationTrackNode.h"
#include "PianoSequence.h"
#include "AutomationSequence.h"
#include "AutomationEvent.h"
#include "KeySignaturesSequence.h"
#include "TimeSignaturesSequence.h"
#include "AnnotationsSequence.h"
#include "Pattern.h"
#include "Clip.h"
#include "Transport.h"
#include "Workspace.h"
#include "AudioCore.h"
#include "RootNode.h"
#include "PianoRoll.h"
#include "PatternRoll.h"
#include "NoteComponent.h"

namespace AgentEngine::Detail::Context
{
    inline String describeInstrument(const String &instrumentId)
    {
        if (!App::isWorkspaceInitialized())
        {
            return {};
        }
        if (auto *inst = App::Workspace().getAudioCore().findInstrumentById(instrumentId))
        {
            return inst->getName();
        }
        return {};
    }

    inline String describeClipModifiers(const Clip &clip)
    {
        if (!clip.hasModifiers())
        {
            return {};
        }
        StringArray parts;
        for (const auto &mod : clip.getModifiers())
        {
            if (mod != nullptr)
            {
                parts.add(mod->getDescription());
            }
        }
        return parts.joinIntoString(", ");
    }

    inline String formatKeySignatureShort(const KeySignatureEvent &ks,
        const Temperament::Period &defaultNames)
    {
        const String root = ks.getRootKeyNameOfDefault(defaultNames);
        const String scaleName = (ks.getScale() != nullptr) ? ks.getScale()->getUnlocalizedName() : String();
        if (scaleName.equalsIgnoreCase("Ionian"))  return root + " major";
        if (scaleName.equalsIgnoreCase("Aeolian")) return root + " minor";
        return root + " " + scaleName;
    }
}

namespace AgentEngine
{
    Array<TimeSignatureSegment> ContextBuilder::getTimeSignatureMap(const ProjectNode &project)
    {
        auto *timeline = project.getTimeline();
        return MusicNotation::buildTimeSignatureMap(
            timeline != nullptr ? timeline->getTimeSignaturesSequence() : nullptr);
    }

    int ContextBuilder::getPrimaryTempoBpm(const ProjectNode &project)
    {
        for (auto *autoTrack : project.findChildrenOfType<AutomationTrackNode>())
        {
            if (autoTrack->isTempoTrack())
            {
                auto *seq = static_cast<AutomationSequence *>(autoTrack->getSequence());
                if (seq != nullptr && seq->size() > 0)
                {
                    if (auto *ev = dynamic_cast<AutomationEvent *>(seq->getUnchecked(0)))
                    {
                        return ev->getControllerValueAsBPM();
                    }
                }
            }
        }
        return Globals::Defaults::tempoBpm;
    }

    ProjectNode *ContextBuilder::findActiveProject()
    {
        if (!App::isWorkspaceInitialized())
        {
            return nullptr;
        }
        auto *root = App::Workspace().getTreeRoot();
        if (root == nullptr)
        {
            return nullptr;
        }
        auto *active = root->findActiveNode();
        if (auto *proj = dynamic_cast<ProjectNode *>(active))
        {
            return proj;
        }
        if (active != nullptr)
        {
            return active->findParentOfType<ProjectNode>();
        }
        return nullptr;
    }

    SelectionSnapshot ContextBuilder::captureSelection(ProjectNode &project, AgentIdMap &idMap)
    {
        SelectionSnapshot snap;
        auto *roll = project.getLastFocusedRoll();
        auto *pianoRoll = dynamic_cast<PianoRoll *>(roll);
        if (pianoRoll == nullptr)
        {
            return snap;
        }

        const auto &lasso = pianoRoll->getLassoSelection();
        if (lasso.getNumSelected() == 0)
        {
            return snap;
        }

        const auto &activeClip = pianoRoll->getActiveClip();
        if (!activeClip.isValid() || activeClip.getPattern() == nullptr ||
            activeClip.getPattern()->getTrack() == nullptr)
        {
            return snap;
        }

        auto *track = activeClip.getPattern()->getTrack();
        snap.hasSelection = true;
        snap.internalTrackId = track->getTrackId();
        snap.trackShortId = idMap.getOrAssignTrackId(snap.internalTrackId);
        snap.trackName = track->getTrackName();
        snap.minBeat = FLT_MAX;
        snap.maxBeat = -FLT_MAX;
        snap.minKey = INT_MAX;
        snap.maxKey = INT_MIN;

        for (int i = 0; i < lasso.getNumSelected(); ++i)
        {
            if (auto *nc = dynamic_cast<NoteComponent *>(lasso.getSelectedItem(i)))
            {
                const auto &n = nc->getNote();
                snap.noteIds.add(n.getId());
                snap.noteShortIds.add(idMap.getOrAssignNoteId(snap.internalTrackId, n.getId()));
                const float absBeat = activeClip.getBeat() + n.getBeat();
                const int absKey = activeClip.getKey() + n.getKey();
                snap.minBeat = jmin(snap.minBeat, absBeat);
                snap.maxBeat = jmax(snap.maxBeat, absBeat + n.getLength());
                snap.minKey = jmin(snap.minKey, absKey);
                snap.maxKey = jmax(snap.maxKey, absKey);
            }
        }

        if (snap.noteIds.isEmpty())
        {
            snap.hasSelection = false;
        }
        return snap;
    }

    String ContextBuilder::buildStatusHeader(ProjectNode &project, AgentIdMap &idMap,
        const SelectionSnapshot *selection)
    {
        const auto tsMap = getTimeSignatureMap(project);
        const auto *info = project.getProjectInfo();
        const auto temperament = info != nullptr ? info->getTemperament() : nullptr;
        const auto beatRange = project.getProjectBeatRange();
        const int bpm = getPrimaryTempoBpm(project);
        const int lastBar = jmax(1, MusicNotation::beatToBarBeat(
            jmax(0.f, beatRange.getEnd() - 0.001f), tsMap).bar);

        StringArray lines;
        lines.add(String::fromUTF8("[Helio 状态]"));

        // Line 1: project summary
        String tsText = "4/4";
        if (auto *tl = project.getTimeline())
        {
            auto *tsSeq = tl->getTimeSignaturesSequence();
            if (tsSeq != nullptr && tsSeq->size() > 0)
            {
                if (auto *ev = dynamic_cast<TimeSignatureEvent *>(tsSeq->getUnchecked(0)))
                {
                    tsText = String(ev->getNumerator()) + "/" + String(ev->getDenominator());
                }
            }
        }

        String keyText = "C major";
        if (auto *tl = project.getTimeline())
        {
            auto *ksSeq = tl->getKeySignaturesSequence();
            if (ksSeq != nullptr && ksSeq->size() > 0 && temperament != nullptr)
            {
                if (auto *ev = dynamic_cast<KeySignatureEvent *>(ksSeq->getUnchecked(0)))
                {
                    keyText = Detail::Context::formatKeySignatureShort(*ev, temperament->getPeriod());
                }
            }
        }

        const String title = info != nullptr ? info->getFullName() : String("Untitled");
        lines.add(String::fromUTF8("工程：") + title +
            String::fromUTF8(" · ") + String(bpm) + " BPM" +
            String::fromUTF8(" · ") + tsText +
            String::fromUTF8(" · ") + keyText +
            String::fromUTF8(" · 共 ") + String(lastBar) + String::fromUTF8(" 小节"));

        // Line 2: tracks summary (use findChildrenOfType<MidiTrackNode> to exclude virtual timeline tracks)
        StringArray trackDescs;
        for (auto *track : project.findChildrenOfType<MidiTrackNode>())
        {
            const String tid = idMap.getOrAssignTrackId(track->getTrackId());
            if (auto *piano = dynamic_cast<PianoTrackNode *>(track))
            {
                const auto *seq = piano->getSequence();
                int noteCount = 0;
                int minKey = INT_MAX, maxKey = INT_MIN;
                float minBeat = FLT_MAX, maxBeat = -FLT_MAX;
                const auto &clips = piano->getPattern()->getClips();
                const float clipBeatOff = clips.isEmpty() ? 0.f : clips.getUnchecked(0)->getBeat();
                const int clipKeyOff = clips.isEmpty() ? 0 : clips.getUnchecked(0)->getKey();

                if (seq != nullptr)
                {
                    for (int i = 0; i < seq->size(); ++i)
                    {
                        if (auto *n = dynamic_cast<Note *>(seq->getUnchecked(i)))
                        {
                            noteCount++;
                            minKey = jmin(minKey, clipKeyOff + n->getKey());
                            maxKey = jmax(maxKey, clipKeyOff + n->getKey());
                            minBeat = jmin(minBeat, clipBeatOff + n->getBeat());
                            maxBeat = jmax(maxBeat, clipBeatOff + n->getBeat() + n->getLength());
                        }
                    }
                }

                String desc = tid + " " + piano->getTrackName();
                String instName = Detail::Context::describeInstrument(piano->getTrackInstrumentId());
                StringArray meta;
                if (instName.isNotEmpty()) meta.add(instName);
                if (noteCount > 0)
                {
                    const int b1 = MusicNotation::beatToBarBeat(minBeat, tsMap).bar;
                    const int b2 = MusicNotation::beatToBarBeat(jmax(minBeat, maxBeat - 0.001f), tsMap).bar;
                    meta.add(String(b1) + String::fromUTF8("–") + String(b2) + String::fromUTF8(" 小节"));
                    meta.add(String(noteCount) + String::fromUTF8(" 音"));
                    meta.add(MusicNotation::formatMidiKey(minKey) + String::fromUTF8("–") + MusicNotation::formatMidiKey(maxKey));
                }
                else
                {
                    meta.add(String::fromUTF8("空"));
                }
                desc += String::fromUTF8("（") + meta.joinIntoString(String::fromUTF8("，")) + String::fromUTF8("）");
                trackDescs.add(desc);
            }
        }
        lines.add(String::fromUTF8("轨道：") + (trackDescs.isEmpty() ? String::fromUTF8("无") : trackDescs.joinIntoString(String::fromUTF8("；"))));

        // Line 3: current view
        if (auto *roll = project.getLastFocusedRoll())
        {
            const int visStart = MusicNotation::beatToBarBeat(roll->getFirstBeat(), tsMap).bar;
            const int visEnd = MusicNotation::beatToBarBeat(jmax(roll->getFirstBeat(), roll->getLastBeat() - 0.001f), tsMap).bar;
            if (auto *pr = dynamic_cast<PianoRoll *>(roll))
            {
                const auto &clip = pr->getActiveClip();
                const String name = (clip.isValid() && clip.getPattern() && clip.getPattern()->getTrack())
                    ? clip.getPattern()->getTrack()->getTrackName() : String("?");
                lines.add(String::fromUTF8("当前：") + name + String::fromUTF8(" 的钢琴卷帘，范围 ") +
                    String(visStart) + String::fromUTF8("–") + String(visEnd) + String::fromUTF8(" 小节"));
            }
            else if (dynamic_cast<PatternRoll *>(roll) != nullptr)
            {
                lines.add(String::fromUTF8("当前：编排视图，范围 ") +
                    String(visStart) + String::fromUTF8("–") + String(visEnd) + String::fromUTF8(" 小节"));
            }
        }

        // Line 4: selection
        if (selection != nullptr && selection->hasSelection)
        {
            const String posStart = MusicNotation::formatBeat(selection->minBeat, tsMap);
            const String posEnd = MusicNotation::formatBeat(selection->maxBeat, tsMap);
            String idSummary;
            if (!selection->noteShortIds.isEmpty())
            {
                idSummary = (selection->noteShortIds.size() == 1)
                    ? selection->noteShortIds[0]
                    : (selection->noteShortIds[0] + String::fromUTF8("–") + selection->noteShortIds[selection->noteShortIds.size() - 1]);
            }
            lines.add(String::fromUTF8("选区：") + selection->trackName + " " + String(selection->noteIds.size()) +
                String::fromUTF8(" 个音，") + posStart + String::fromUTF8("–") + posEnd + String::fromUTF8("，") +
                MusicNotation::formatMidiKey(selection->minKey) + String::fromUTF8("–") +
                MusicNotation::formatMidiKey(selection->maxKey) +
                (idSummary.isNotEmpty() ? String::fromUTF8("（") + idSummary + String::fromUTF8("）") : String()));
        }

        return lines.joinIntoString("\n");
    }

    var ContextBuilder::buildProjectDetails(ProjectNode &project, AgentIdMap &idMap,
        const SelectionSnapshot *selection)
    {
        auto *root = new DynamicObject();
        const auto tsMap = getTimeSignatureMap(project);
        const auto *info = project.getProjectInfo();
        const auto temperament = info != nullptr ? info->getTemperament() : nullptr;
        const auto beatRange = project.getProjectBeatRange();

        root->setProperty("title", info != nullptr ? info->getFullName() : String("Untitled"));
        root->setProperty("temperament", temperament != nullptr ? temperament->getName() : String());
        root->setProperty("period_size", temperament != nullptr ? temperament->getPeriodSize() : 12);
        root->setProperty("tempo_bpm", getPrimaryTempoBpm(project));
        root->setProperty("start_beat", beatRange.getStart());
        root->setProperty("end_beat", beatRange.getEnd());
        root->setProperty("length_bars", MusicNotation::beatToBarBeat(jmax(0.f, beatRange.getEnd() - 0.001f), tsMap).bar);
        root->setProperty("playhead", MusicNotation::formatBeat(project.getTransport().getSeekBeat(), tsMap));

        // Tempo changes (up to 8 if more than 2 points)
        Array<var> tempoPoints;
        for (auto *autoTrack : project.findChildrenOfType<AutomationTrackNode>())
        {
            if (autoTrack->isTempoTrack())
            {
                auto *seq = static_cast<AutomationSequence *>(autoTrack->getSequence());
                if (seq != nullptr && seq->size() > 2)
                {
                    const int limit = jmin(8, seq->size());
                    for (int i = 0; i < limit; ++i)
                    {
                        if (auto *ev = dynamic_cast<AutomationEvent *>(seq->getUnchecked(i)))
                        {
                            auto *pt = new DynamicObject();
                            pt->setProperty("at", MusicNotation::formatBeat(ev->getBeat(), tsMap));
                            pt->setProperty("bpm", ev->getControllerValueAsBPM());
                            tempoPoints.add(var(pt));
                        }
                    }
                }
                break;
            }
        }
        root->setProperty("tempo_changes", tempoPoints);

        // Timeline events
        Array<var> keySigs, timeSigs, markers;
        if (auto *tl = project.getTimeline())
        {
            if (auto *ksSeq = tl->getKeySignaturesSequence())
            {
                for (int i = 0; i < ksSeq->size(); ++i)
                {
                    if (auto *ks = dynamic_cast<KeySignatureEvent *>(ksSeq->getUnchecked(i)))
                    {
                        auto *obj = new DynamicObject();
                        obj->setProperty("id", idMap.getOrAssignKeySignatureId(ks->getId()));
                        obj->setProperty("at", MusicNotation::formatBeat(ks->getBeat(), tsMap));
                        obj->setProperty("root", temperament != nullptr
                            ? ks->getRootKeyNameOfDefault(temperament->getPeriod())
                            : MusicNotation::formatMidiKey(ks->getRootKey()));
                        obj->setProperty("scale", ks->getScale() != nullptr ? ks->getScale()->getUnlocalizedName() : String());
                        keySigs.add(var(obj));
                    }
                }
            }
            if (auto *tsSeq = tl->getTimeSignaturesSequence())
            {
                for (int i = 0; i < tsSeq->size(); ++i)
                {
                    if (auto *ts = dynamic_cast<TimeSignatureEvent *>(tsSeq->getUnchecked(i)))
                    {
                        auto *obj = new DynamicObject();
                        obj->setProperty("id", idMap.getOrAssignTimeSignatureId(ts->getId()));
                        obj->setProperty("at", MusicNotation::formatBeat(ts->getBeat(), tsMap));
                        obj->setProperty("numerator", ts->getNumerator());
                        obj->setProperty("denominator", ts->getDenominator());
                        timeSigs.add(var(obj));
                    }
                }
            }
            if (auto *anSeq = tl->getAnnotationsSequence())
            {
                for (int i = 0; i < anSeq->size(); ++i)
                {
                    if (auto *an = dynamic_cast<AnnotationEvent *>(anSeq->getUnchecked(i)))
                    {
                        auto *obj = new DynamicObject();
                        obj->setProperty("id", idMap.getOrAssignMarkerId(an->getId()));
                        obj->setProperty("at", MusicNotation::formatBeat(an->getBeat(), tsMap));
                        obj->setProperty("text", an->getDescription());
                        markers.add(var(obj));
                    }
                }
            }
        }
        root->setProperty("key_signatures", keySigs);
        root->setProperty("time_signatures", timeSigs);
        root->setProperty("markers", markers);

        // Real tracks only (exclude virtual timeline tracks)
        Array<var> tracks;
        for (auto *track : project.findChildrenOfType<MidiTrackNode>())
        {
            auto *tObj = new DynamicObject();
            tObj->setProperty("id", idMap.getOrAssignTrackId(track->getTrackId()));
            tObj->setProperty("name", track->getTrackName());
            tObj->setProperty("instrument", Detail::Context::describeInstrument(track->getTrackInstrumentId()));
            tObj->setProperty("channel", track->getTrackChannel());

            if (dynamic_cast<PianoTrackNode *>(track) != nullptr)
            {
                tObj->setProperty("type", "piano");
                auto *seq = track->getSequence();
                int noteCount = 0;
                int minKey = INT_MAX, maxKey = INT_MIN;
                float minBeat = FLT_MAX, maxBeat = -FLT_MAX;
                if (seq != nullptr)
                {
                    for (int i = 0; i < seq->size(); ++i)
                    {
                        if (auto *n = dynamic_cast<Note *>(seq->getUnchecked(i)))
                        {
                            noteCount++;
                            minKey = jmin(minKey, n->getKey());
                            maxKey = jmax(maxKey, n->getKey());
                            minBeat = jmin(minBeat, n->getBeat());
                            maxBeat = jmax(maxBeat, n->getBeat() + n->getLength());
                        }
                    }
                }
                tObj->setProperty("note_count", noteCount);
                if (noteCount > 0)
                {
                    tObj->setProperty("pitch_range", MusicNotation::formatMidiKey(minKey) + "-" + MusicNotation::formatMidiKey(maxKey));
                    tObj->setProperty("beat_range", String(minBeat, 2) + "-" + String(maxBeat, 2));
                }
            }
            else if (auto *autoTrack = dynamic_cast<AutomationTrackNode *>(track))
            {
                tObj->setProperty("type", autoTrack->isTempoTrack() ? "tempo" : "automation");
                tObj->setProperty("controller", autoTrack->getTrackControllerNumber());
            }

            Array<var> clips;
            if (auto *pattern = track->getPattern())
            {
                for (const auto *clip : pattern->getClips())
                {
                    auto *cObj = new DynamicObject();
                    cObj->setProperty("id", idMap.getOrAssignClipId(track->getTrackId(), clip->getId()));
                    cObj->setProperty("at_bar", MusicNotation::beatToBarBeat(clip->getBeat(), tsMap).bar);
                    cObj->setProperty("beat", clip->getBeat());
                    cObj->setProperty("transpose", clip->getKey());
                    cObj->setProperty("volume", clip->getVelocity());
                    cObj->setProperty("muted", clip->isMuted());
                    cObj->setProperty("solo", clip->isSoloed());
                    const String modDesc = Detail::Context::describeClipModifiers(*clip);
                    if (modDesc.isNotEmpty())
                    {
                        cObj->setProperty("modifiers", modDesc);
                    }
                    clips.add(var(cObj));
                }
            }
            tObj->setProperty("clips", clips);
            tracks.add(var(tObj));
        }
        root->setProperty("tracks", tracks);

        // Available instruments
        Array<var> instNames;
        if (App::isWorkspaceInitialized())
        {
            for (auto *inst : App::Workspace().getAudioCore().getInstrumentsExceptInternal())
            {
                instNames.add(inst->getName());
            }
        }
        root->setProperty("available_instruments", instNames);

        // Selection snapshot
        if (selection != nullptr && selection->hasSelection)
        {
            auto *selObj = new DynamicObject();
            selObj->setProperty("track", selection->trackShortId);
            selObj->setProperty("track_name", selection->trackName);
            selObj->setProperty("note_count", selection->noteIds.size());
            selObj->setProperty("from", MusicNotation::formatBeat(selection->minBeat, tsMap));
            selObj->setProperty("to", MusicNotation::formatBeat(selection->maxBeat, tsMap));
            selObj->setProperty("pitch_range", MusicNotation::formatMidiKey(selection->minKey) + "-" +
                MusicNotation::formatMidiKey(selection->maxKey));
            Array<var> ids;
            for (const auto &sid : selection->noteShortIds)
            {
                ids.add(sid);
            }
            selObj->setProperty("note_ids", ids);
            root->setProperty("selection", var(selObj));
        }

        return var(root);
    }
}
