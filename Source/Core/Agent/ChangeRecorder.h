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

class ProjectNode;
class MidiTrack;
class MidiEvent;

#include "ProjectListener.h"
#include "Note.h"
#include "Clip.h"

namespace AgentEngine
{
    struct TrackChangeSummary final
    {
        String trackId;
        int notesAdded = 0;
        int notesChanged = 0;
        int notesRemoved = 0;
        int clipsAdded = 0;
        int clipsChanged = 0;
        int clipsRemoved = 0;
        bool propertiesChanged = false;
        bool hasBeatRange = false;
        float minBeat = FLT_MAX;
        float maxBeat = -FLT_MAX;
        bool hasKeyRange = false;
        int minKey = INT_MAX;
        int maxKey = INT_MIN;
        Array<Note> touchedNotes; // live copies of added/modified notes (sequence-relative)
    };

    struct ChangeSummary final
    {
        bool hasAnyChange() const noexcept;
        bool hasTimelineChange() const noexcept;
        int getTotalNoteChanges() const noexcept;
        int getNumTouchedPianoTracks() const noexcept;
        Range<float> getCombinedBeatRange() const noexcept;
        StringArray getTouchedTrackIds() const;

        StringArray addedTrackIds;
        StringArray removedTrackIds;
        int keySignaturesChanged = 0;
        int timeSignaturesChanged = 0;
        int markersChanged = 0;
        int automationEventsChanged = 0;

        Array<TrackChangeSummary> trackChanges;
    };

    // Scoped ProjectListener that records mutations only while attached during tool execution.
    class ChangeRecorder final : public ProjectListener
    {
    public:

        ChangeRecorder() = default;
        ~ChangeRecorder() override;

        void attach(ProjectNode &projectNode);
        void detach();
        bool isAttached() const noexcept { return this->project != nullptr; }

        void reset();
        const ChangeSummary &getSummary() const noexcept { return this->summary; }

        // ProjectListener overrides
        void onAddMidiEvent(const MidiEvent &event) override;
        void onChangeMidiEvent(const MidiEvent &oldEvent, const MidiEvent &newEvent) override;
        void onRemoveMidiEvent(const MidiEvent &event) override;

        void onAddClip(const Clip &clip) override;
        void onChangeClip(const Clip &oldClip, const Clip &newClip) override;
        void onRemoveClip(const Clip &clip) override;

        void onAddTrack(MidiTrack *const track) override;
        void onRemoveTrack(MidiTrack *const track) override;
        void onChangeTrackProperties(MidiTrack *const track) override;

    private:

        TrackChangeSummary &getOrCreateTrackSummary(const String &trackId);
        void recordNoteBounds(TrackChangeSummary &ts, const Note &note);
        void recordNoteTouched(TrackChangeSummary &ts, const Note &note);
        void recordEvent(const MidiEvent &event, bool isAdd, bool isChange, bool isRemove);

        ProjectNode *project = nullptr;
        ChangeSummary summary;
    };

    class ScopedChangeRecording final
    {
    public:
        ScopedChangeRecording(ChangeRecorder &rec, ProjectNode &proj) : recorder(rec)
        {
            this->recorder.attach(proj);
        }
        ~ScopedChangeRecording()
        {
            this->recorder.detach();
        }
    private:
        ChangeRecorder &recorder;
        JUCE_DECLARE_NON_COPYABLE(ScopedChangeRecording)
    };
}
