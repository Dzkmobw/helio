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
#include "AgentIdMap.h"
#include "ProjectNode.h"
#include "MidiTrackNode.h"
#include "PianoTrackNode.h"
#include "PianoSequence.h"
#include "Pattern.h"

namespace AgentEngine::Detail::IdMap
{
    inline String makeCompositeKey(const String &trackId, int32 id)
    {
        return trackId + "::" + String(id);
    }
}

namespace AgentEngine
{
    void AgentIdMap::clear()
    {
        this->nextTrackSeq = 1;
        this->nextNoteSeq = 1;
        this->nextClipSeq = 1;
        this->nextKeySeq = 1;
        this->nextTimeSigSeq = 1;
        this->nextMarkerSeq = 1;

        this->trackInternalToShort.clear();
        this->trackShortToInternal.clear();
        this->noteInternalToShort.clear();
        this->noteShortToInternal.clear();
        this->clipInternalToShort.clear();
        this->clipShortToInternal.clear();
        this->keyInternalToShort.clear();
        this->keyShortToInternal.clear();
        this->timeSigInternalToShort.clear();
        this->timeSigShortToInternal.clear();
        this->markerInternalToShort.clear();
        this->markerShortToInternal.clear();
    }

    String AgentIdMap::getOrAssignTrackId(const String &internalTrackId)
    {
        if (this->trackInternalToShort.contains(internalTrackId))
        {
            return this->trackInternalToShort[internalTrackId];
        }
        const String shortId = "t" + String(this->nextTrackSeq++);
        this->trackInternalToShort.set(internalTrackId, shortId);
        this->trackShortToInternal.set(shortId, internalTrackId);
        return shortId;
    }

    String AgentIdMap::getOrAssignNoteId(const String &internalTrackId, MidiEvent::Id noteId)
    {
        const String key = Detail::IdMap::makeCompositeKey(internalTrackId, noteId);
        if (this->noteInternalToShort.contains(key))
        {
            return this->noteInternalToShort[key];
        }
        const String shortId = "n" + String(this->nextNoteSeq++);
        this->noteInternalToShort.set(key, shortId);
        this->noteShortToInternal.set(shortId, { internalTrackId, noteId });
        return shortId;
    }

    String AgentIdMap::getOrAssignClipId(const String &internalTrackId, Clip::Id clipId)
    {
        const String key = Detail::IdMap::makeCompositeKey(internalTrackId, clipId);
        if (this->clipInternalToShort.contains(key))
        {
            return this->clipInternalToShort[key];
        }
        const String shortId = "c" + String(this->nextClipSeq++);
        this->clipInternalToShort.set(key, shortId);
        this->clipShortToInternal.set(shortId, { internalTrackId, clipId });
        return shortId;
    }

    String AgentIdMap::getOrAssignKeySignatureId(MidiEvent::Id eventId)
    {
        if (this->keyInternalToShort.contains(eventId))
        {
            return this->keyInternalToShort[eventId];
        }
        const String shortId = "k" + String(this->nextKeySeq++);
        this->keyInternalToShort.set(eventId, shortId);
        this->keyShortToInternal.set(shortId, eventId);
        return shortId;
    }

    String AgentIdMap::getOrAssignTimeSignatureId(MidiEvent::Id eventId)
    {
        if (this->timeSigInternalToShort.contains(eventId))
        {
            return this->timeSigInternalToShort[eventId];
        }
        const String shortId = "s" + String(this->nextTimeSigSeq++);
        this->timeSigInternalToShort.set(eventId, shortId);
        this->timeSigShortToInternal.set(shortId, eventId);
        return shortId;
    }

    String AgentIdMap::getOrAssignMarkerId(MidiEvent::Id eventId)
    {
        if (this->markerInternalToShort.contains(eventId))
        {
            return this->markerInternalToShort[eventId];
        }
        const String shortId = "m" + String(this->nextMarkerSeq++);
        this->markerInternalToShort.set(eventId, shortId);
        this->markerShortToInternal.set(shortId, eventId);
        return shortId;
    }

    String AgentIdMap::resolveInternalTrackId(const String &shortId) const
    {
        if (this->trackShortToInternal.contains(shortId))
        {
            return this->trackShortToInternal[shortId];
        }
        return {};
    }

    bool AgentIdMap::resolveNoteRef(const String &shortId, EventRef &outRef) const
    {
        if (!this->noteShortToInternal.contains(shortId))
        {
            return false;
        }
        outRef = this->noteShortToInternal[shortId];
        return true;
    }

    bool AgentIdMap::resolveClipRef(const String &shortId, ClipRef &outRef) const
    {
        if (!this->clipShortToInternal.contains(shortId))
        {
            return false;
        }
        outRef = this->clipShortToInternal[shortId];
        return true;
    }

    bool AgentIdMap::resolveKeySignatureId(const String &shortId, MidiEvent::Id &outId) const
    {
        if (!this->keyShortToInternal.contains(shortId))
        {
            return false;
        }
        outId = this->keyShortToInternal[shortId];
        return true;
    }

    bool AgentIdMap::resolveTimeSignatureId(const String &shortId, MidiEvent::Id &outId) const
    {
        if (!this->timeSigShortToInternal.contains(shortId))
        {
            return false;
        }
        outId = this->timeSigShortToInternal[shortId];
        return true;
    }

    bool AgentIdMap::resolveMarkerId(const String &shortId, MidiEvent::Id &outId) const
    {
        if (!this->markerShortToInternal.contains(shortId))
        {
            return false;
        }
        outId = this->markerShortToInternal[shortId];
        return true;
    }

    MidiTrackNode *AgentIdMap::findTrackNode(ProjectNode &project,
        const String &trackOrName, String &outError) const
    {
        const auto query = trackOrName.trim();
        if (query.isEmpty())
        {
            outError = "track parameter is empty";
            return nullptr;
        }

        const auto allTracks = project.findChildrenOfType<MidiTrackNode>();

        // 1. Short ID lookup.
        const auto mappedInternal = this->resolveInternalTrackId(query);
        if (mappedInternal.isNotEmpty())
        {
            for (auto *track : allTracks)
            {
                if (track->getTrackId() == mappedInternal)
                {
                    return track;
                }
            }
            outError = "track '" + query + "' no longer exists (may have been deleted)";
            return nullptr;
        }

        // 2. Direct internal ID fallback.
        for (auto *track : allTracks)
        {
            if (track->getTrackId() == query)
            {
                return track;
            }
        }

        // 3. Name match (case-insensitive).
        Array<MidiTrackNode *> matches;
        for (auto *track : allTracks)
        {
            if (track->getTrackName().equalsIgnoreCase(query))
            {
                matches.add(track);
            }
        }

        if (matches.size() == 1)
        {
            return matches.getUnchecked(0);
        }

        if (matches.size() > 1)
        {
            outError = "multiple tracks named '" + query + "'; use short track id instead";
            return nullptr;
        }

        outError = "track '" + query + "' not found; call get_project first";
        return nullptr;
    }

    PianoTrackNode *AgentIdMap::findPianoTrackNode(ProjectNode &project,
        const String &trackOrName, String &outError) const
    {
        auto *track = this->findTrackNode(project, trackOrName, outError);
        if (track == nullptr)
        {
            return nullptr;
        }
        auto *piano = dynamic_cast<PianoTrackNode *>(track);
        if (piano == nullptr)
        {
            outError = "track '" + trackOrName + "' is not a piano track";
            return nullptr;
        }
        return piano;
    }

    bool AgentIdMap::findLiveNote(const PianoSequence *sequence, MidiEvent::Id noteId, Note &outNote)
    {
        if (sequence == nullptr)
        {
            return false;
        }
        for (int i = 0; i < sequence->size(); ++i)
        {
            if (auto *note = dynamic_cast<Note *>(sequence->getUnchecked(i)))
            {
                if (note->getId() == noteId)
                {
                    outNote = *note;
                    return true;
                }
            }
        }
        return false;
    }

    bool AgentIdMap::findLiveClip(const MidiTrackNode *track, Clip::Id clipId, Clip &outClip)
    {
        if (track == nullptr || track->getPattern() == nullptr)
        {
            return false;
        }
        for (const auto *clip : track->getPattern()->getClips())
        {
            if (clip->getId() == clipId)
            {
                outClip = *clip;
                return true;
            }
        }
        return false;
    }

    bool AgentIdMap::findLiveEventById(const MidiSequence *sequence,
        MidiEvent::Id eventId, const MidiEvent *&outEvent)
    {
        if (sequence == nullptr)
        {
            return false;
        }
        for (int i = 0; i < sequence->size(); ++i)
        {
            const auto *ev = sequence->getUnchecked(i);
            if (ev != nullptr && ev->getId() == eventId)
            {
                outEvent = ev;
                return true;
            }
        }
        return false;
    }
}
