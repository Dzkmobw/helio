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
#include "ChangeRecorder.h"
#include "ProjectNode.h"
#include "MidiTrack.h"
#include "MidiSequence.h"
#include "MidiEvent.h"
#include "Pattern.h"

namespace AgentEngine::Detail::Recorder
{
    inline float getFirstClipBeatOffset(const MidiSequence *seq)
    {
        if (seq != nullptr && seq->getTrack() != nullptr && seq->getTrack()->getPattern() != nullptr)
        {
            const auto &clips = seq->getTrack()->getPattern()->getClips();
            if (!clips.isEmpty())
            {
                return clips.getUnchecked(0)->getBeat();
            }
        }
        return 0.f;
    }

    inline int getFirstClipKeyOffset(const MidiSequence *seq)
    {
        if (seq != nullptr && seq->getTrack() != nullptr && seq->getTrack()->getPattern() != nullptr)
        {
            const auto &clips = seq->getTrack()->getPattern()->getClips();
            if (!clips.isEmpty())
            {
                return clips.getUnchecked(0)->getKey();
            }
        }
        return 0;
    }
}

namespace AgentEngine
{
    bool ChangeSummary::hasAnyChange() const noexcept
    {
        if (!this->addedTrackIds.isEmpty() || !this->removedTrackIds.isEmpty() ||
            this->hasTimelineChange() || this->automationEventsChanged > 0)
        {
            return true;
        }

        for (const auto &tc : this->trackChanges)
        {
            if (tc.notesAdded > 0 || tc.notesChanged > 0 || tc.notesRemoved > 0 ||
                tc.clipsAdded > 0 || tc.clipsChanged > 0 || tc.clipsRemoved > 0 ||
                tc.propertiesChanged)
            {
                return true;
            }
        }

        return false;
    }

    bool ChangeSummary::hasTimelineChange() const noexcept
    {
        return this->keySignaturesChanged > 0 ||
            this->timeSignaturesChanged > 0 ||
            this->markersChanged > 0;
    }

    int ChangeSummary::getTotalNoteChanges() const noexcept
    {
        int total = 0;
        for (const auto &tc : this->trackChanges)
        {
            total += tc.notesAdded + tc.notesChanged + tc.notesRemoved;
        }
        return total;
    }

    int ChangeSummary::getNumTouchedPianoTracks() const noexcept
    {
        int count = 0;
        for (const auto &tc : this->trackChanges)
        {
            if (tc.notesAdded > 0 || tc.notesChanged > 0 || tc.notesRemoved > 0)
            {
                ++count;
            }
        }
        return count;
    }

    Range<float> ChangeSummary::getCombinedBeatRange() const noexcept
    {
        bool found = false;
        float minB = FLT_MAX;
        float maxB = -FLT_MAX;
        for (const auto &tc : this->trackChanges)
        {
            if (tc.hasBeatRange)
            {
                minB = jmin(minB, tc.minBeat);
                maxB = jmax(maxB, tc.maxBeat);
                found = true;
            }
        }
        return found ? Range<float>(minB, maxB) : Range<float>(0.f, 0.f);
    }

    StringArray ChangeSummary::getTouchedTrackIds() const
    {
        StringArray ids;
        for (const auto &tc : this->trackChanges)
        {
            ids.addIfNotAlreadyThere(tc.trackId);
        }
        return ids;
    }

    ChangeRecorder::~ChangeRecorder()
    {
        this->detach();
    }

    void ChangeRecorder::attach(ProjectNode &projectNode)
    {
        this->detach();
        this->project = &projectNode;
        this->project->addListener(this);
    }

    void ChangeRecorder::detach()
    {
        if (this->project != nullptr)
        {
            this->project->removeListener(this);
            this->project = nullptr;
        }
    }

    void ChangeRecorder::reset()
    {
        this->summary = {};
    }

    TrackChangeSummary &ChangeRecorder::getOrCreateTrackSummary(const String &trackId)
    {
        for (auto &tc : this->summary.trackChanges)
        {
            if (tc.trackId == trackId)
            {
                return tc;
            }
        }

        TrackChangeSummary fresh;
        fresh.trackId = trackId;
        this->summary.trackChanges.add(std::move(fresh));
        return this->summary.trackChanges.getReference(this->summary.trackChanges.size() - 1);
    }

    void ChangeRecorder::recordNoteBounds(TrackChangeSummary &ts, const Note &note)
    {
        const float beatOffset = Detail::Recorder::getFirstClipBeatOffset(note.getSequence());
        const int keyOffset = Detail::Recorder::getFirstClipKeyOffset(note.getSequence());
        const float absStart = beatOffset + note.getBeat();
        const float absEnd = absStart + note.getLength();
        const int absKey = keyOffset + note.getKey();

        ts.hasBeatRange = true;
        ts.minBeat = jmin(ts.minBeat, absStart);
        ts.maxBeat = jmax(ts.maxBeat, absEnd);

        ts.hasKeyRange = true;
        ts.minKey = jmin(ts.minKey, absKey);
        ts.maxKey = jmax(ts.maxKey, absKey);
    }

    void ChangeRecorder::recordNoteTouched(TrackChangeSummary &ts, const Note &note)
    {
        for (int i = 0; i < ts.touchedNotes.size(); ++i)
        {
            if (ts.touchedNotes.getReference(i).getId() == note.getId())
            {
                ts.touchedNotes.set(i, note);
                return;
            }
        }
        ts.touchedNotes.add(note);
    }

    void ChangeRecorder::recordEvent(const MidiEvent &event, bool isAdd, bool isChange, bool isRemove)
    {
        switch (event.getType())
        {
            case MidiEvent::Type::Note:
            {
                const auto *seq = event.getSequence();
                if (seq == nullptr || seq->getTrack() == nullptr)
                {
                    return;
                }
                const auto &note = static_cast<const Note &>(event);
                auto &ts = this->getOrCreateTrackSummary(seq->getTrack()->getTrackId());
                if (isAdd)    { ts.notesAdded++; this->recordNoteBounds(ts, note); this->recordNoteTouched(ts, note); }
                if (isChange) { ts.notesChanged++; this->recordNoteBounds(ts, note); this->recordNoteTouched(ts, note); }
                if (isRemove) { ts.notesRemoved++; this->recordNoteBounds(ts, note); }
                break;
            }
            case MidiEvent::Type::KeySignature:
                this->summary.keySignaturesChanged++;
                break;
            case MidiEvent::Type::TimeSignature:
                this->summary.timeSignaturesChanged++;
                break;
            case MidiEvent::Type::Annotation:
                this->summary.markersChanged++;
                break;
            case MidiEvent::Type::Auto:
                this->summary.automationEventsChanged++;
                break;
            default:
                break;
        }
    }

    void ChangeRecorder::onAddMidiEvent(const MidiEvent &event)
    {
        this->recordEvent(event, true, false, false);
    }

    void ChangeRecorder::onChangeMidiEvent(const MidiEvent &oldEvent, const MidiEvent &newEvent)
    {
        if (oldEvent.getType() == MidiEvent::Type::Note)
        {
            const auto *seq = oldEvent.getSequence();
            if (seq != nullptr && seq->getTrack() != nullptr)
            {
                auto &ts = this->getOrCreateTrackSummary(seq->getTrack()->getTrackId());
                this->recordNoteBounds(ts, static_cast<const Note &>(oldEvent));
            }
        }
        this->recordEvent(newEvent, false, true, false);
    }

    void ChangeRecorder::onRemoveMidiEvent(const MidiEvent &event)
    {
        this->recordEvent(event, false, false, true);
    }

    void ChangeRecorder::onAddClip(const Clip &clip)
    {
        auto &ts = this->getOrCreateTrackSummary(clip.getTrackId());
        ts.clipsAdded++;
    }

    void ChangeRecorder::onChangeClip(const Clip &oldClip, const Clip &newClip)
    {
        auto &ts = this->getOrCreateTrackSummary(newClip.getTrackId());
        ts.clipsChanged++;
    }

    void ChangeRecorder::onRemoveClip(const Clip &clip)
    {
        auto &ts = this->getOrCreateTrackSummary(clip.getTrackId());
        ts.clipsRemoved++;
    }

    void ChangeRecorder::onAddTrack(MidiTrack *const track)
    {
        if (track != nullptr)
        {
            this->summary.addedTrackIds.addIfNotAlreadyThere(track->getTrackId());
        }
    }

    void ChangeRecorder::onRemoveTrack(MidiTrack *const track)
    {
        if (track != nullptr)
        {
            this->summary.removedTrackIds.addIfNotAlreadyThere(track->getTrackId());
        }
    }

    void ChangeRecorder::onChangeTrackProperties(MidiTrack *const track)
    {
        if (track != nullptr)
        {
            auto &ts = this->getOrCreateTrackSummary(track->getTrackId());
            ts.propertiesChanged = true;
        }
    }
}
