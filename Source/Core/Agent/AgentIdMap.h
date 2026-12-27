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
class MidiTrackNode;
class PianoTrackNode;
class PianoSequence;
class MidiSequence;

#include "MidiEvent.h"
#include "Note.h"
#include "Clip.h"
#include "KeySignatureEvent.h"
#include "TimeSignatureEvent.h"
#include "AnnotationEvent.h"

namespace AgentEngine
{
    // Session-scoped short ID map:
    //   t1, t2... -> MidiTrack::getTrackId()
    //   n1, n2... -> (trackId, MidiEvent::Id)
    //   c1, c2... -> (trackId, Clip::Id)
    //   k1, k2... -> KeySignatureEvent::Id
    //   s1, s2... -> TimeSignatureEvent::Id
    //   m1, m2... -> AnnotationEvent::Id
    // Live objects are ALWAYS re-queried from the sequence by internal ID.
    class AgentIdMap final
    {
    public:

        struct EventRef final
        {
            String trackId;
            MidiEvent::Id eventId = 0;
        };

        struct ClipRef final
        {
            String trackId;
            Clip::Id clipId = 0;
        };

        void clear();

        String getOrAssignTrackId(const String &internalTrackId);
        String getOrAssignNoteId(const String &internalTrackId, MidiEvent::Id noteId);
        String getOrAssignClipId(const String &internalTrackId, Clip::Id clipId);
        String getOrAssignKeySignatureId(MidiEvent::Id eventId);
        String getOrAssignTimeSignatureId(MidiEvent::Id eventId);
        String getOrAssignMarkerId(MidiEvent::Id eventId);

        String resolveInternalTrackId(const String &shortId) const;
        bool resolveNoteRef(const String &shortId, EventRef &outRef) const;
        bool resolveClipRef(const String &shortId, ClipRef &outRef) const;
        bool resolveKeySignatureId(const String &shortId, MidiEvent::Id &outId) const;
        bool resolveTimeSignatureId(const String &shortId, MidiEvent::Id &outId) const;
        bool resolveMarkerId(const String &shortId, MidiEvent::Id &outId) const;

        // Resolves either a short ID (e.g. "t1") or a unique track name in the project.
        MidiTrackNode *findTrackNode(ProjectNode &project, const String &trackOrName, String &outError) const;
        PianoTrackNode *findPianoTrackNode(ProjectNode &project, const String &trackOrName, String &outError) const;

        // Re-queries the live Note copy from a PianoSequence by internal event ID.
        static bool findLiveNote(const PianoSequence *sequence, MidiEvent::Id noteId, Note &outNote);

        // Re-queries the live Clip copy from a track's Pattern by internal clip ID.
        static bool findLiveClip(const MidiTrackNode *track, Clip::Id clipId, Clip &outClip);

        // Re-queries live timeline events by internal event ID.
        static bool findLiveEventById(const MidiSequence *sequence, MidiEvent::Id eventId, const MidiEvent *&outEvent);

    private:

        int nextTrackSeq = 1;
        int nextNoteSeq = 1;
        int nextClipSeq = 1;
        int nextKeySeq = 1;
        int nextTimeSigSeq = 1;
        int nextMarkerSeq = 1;

        HashMap<String, String> trackInternalToShort;
        HashMap<String, String> trackShortToInternal;

        HashMap<String, String> noteInternalToShort;
        HashMap<String, EventRef> noteShortToInternal;

        HashMap<String, String> clipInternalToShort;
        HashMap<String, ClipRef> clipShortToInternal;

        HashMap<MidiEvent::Id, String> keyInternalToShort;
        HashMap<String, MidiEvent::Id> keyShortToInternal;

        HashMap<MidiEvent::Id, String> timeSigInternalToShort;
        HashMap<String, MidiEvent::Id> timeSigShortToInternal;

        HashMap<MidiEvent::Id, String> markerInternalToShort;
        HashMap<String, MidiEvent::Id> markerShortToInternal;
    };
}
