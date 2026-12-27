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
#include "VisualDriver.h"
#include "ProjectNode.h"
#include "PianoTrackNode.h"
#include "PatternEditorNode.h"
#include "Pattern.h"
#include "RollBase.h"
#include "PianoRoll.h"
#include "PatternRoll.h"

namespace AgentEngine::Detail::Visual
{
    inline void clampedZoomRoll(RollBase *roll, float minBeat, float maxBeat)
    {
        if (roll == nullptr || maxBeat <= minBeat)
        {
            return;
        }
        const float first = roll->getFirstBeat();
        const float last = roll->getLastBeat();
        if (last <= first)
        {
            return;
        }
        const float clampedMin = jlimit(first, last, minBeat);
        const float clampedMax = jlimit(clampedMin, last, maxBeat);
        if (clampedMax > clampedMin)
        {
            roll->zoomToArea(clampedMin, clampedMax);
        }
    }

    inline void clampedZoomPianoRoll(PianoRoll *pianoRoll,
        int minKey, int maxKey, float minBeat, float maxBeat)
    {
        if (pianoRoll == nullptr)
        {
            return;
        }
        const float first = pianoRoll->getFirstBeat();
        const float last = pianoRoll->getLastBeat();
        if (last <= first)
        {
            return;
        }
        const float clampedMin = jlimit(first, last, minBeat);
        const float clampedMax = jlimit(clampedMin, last, jmax(clampedMin + 1.f, maxBeat));
        const int clampedMinKey = jlimit(0, pianoRoll->getNumKeys() - 1, minKey);
        const int clampedMaxKey = jlimit(clampedMinKey, pianoRoll->getNumKeys() - 1, maxKey);
        pianoRoll->zoomToArea(clampedMinKey, clampedMaxKey, clampedMin, clampedMax);
    }
}

namespace AgentEngine
{
    void VisualDriver::followChanges(ProjectNode &project, const ChangeSummary &summary) const
    {
        if (!this->enabled || !summary.hasAnyChange())
        {
            return;
        }

        // Only drive UI when workspace & layout exist.
        if (!App::isWorkspaceInitialized())
        {
            return;
        }

        // Deleted track: Helio switches to PatternEditorNode automatically if no piano tracks remain.
        if (!summary.removedTrackIds.isEmpty() && summary.getNumTouchedPianoTracks() == 0 &&
            summary.addedTrackIds.isEmpty())
        {
            return;
        }

        // New track created: switch to its piano roll.
        if (!summary.addedTrackIds.isEmpty() && summary.getNumTouchedPianoTracks() == 0)
        {
            const auto trackId = summary.addedTrackIds[0];
            if (auto *piano = project.findTrackById<PianoTrackNode>(trackId))
            {
                const auto &clips = piano->getPattern()->getClips();
                if (!clips.isEmpty())
                {
                    project.setEditableScope(*clips.getUnchecked(0), false);
                }
            }
            return;
        }

        const int touchedPianoTracks = summary.getNumTouchedPianoTracks();

        if (touchedPianoTracks == 1)
        {
            for (const auto &tc : summary.trackChanges)
            {
                if (tc.notesAdded > 0 || tc.notesChanged > 0 || tc.notesRemoved > 0)
                {
                    if (auto *piano = project.findTrackById<PianoTrackNode>(tc.trackId))
                    {
                        const auto &clips = piano->getPattern()->getClips();
                        if (!clips.isEmpty())
                        {
                            project.setEditableScope(*clips.getUnchecked(0), false);
                            if (auto *pr = dynamic_cast<PianoRoll *>(project.getLastFocusedRoll()))
                            {
                                if (tc.hasBeatRange && tc.hasKeyRange)
                                {
                                    Detail::Visual::clampedZoomPianoRoll(pr,
                                        tc.minKey - 2, tc.maxKey + 2,
                                        tc.minBeat, tc.maxBeat);
                                }
                                if (!tc.touchedNotes.isEmpty())
                                {
                                    pr->selectEvents(tc.touchedNotes, true);
                                }
                            }
                        }
                    }
                    break;
                }
            }
            return;
        }

        if (touchedPianoTracks >= 2)
        {
            project.selectFirstChildOfType<PatternEditorNode>();
            const auto range = summary.getCombinedBeatRange();
            if (!range.isEmpty())
            {
                Detail::Visual::clampedZoomRoll(project.getLastFocusedRoll(),
                    range.getStart(), range.getEnd());
            }
            return;
        }
    }

    void VisualDriver::focusRangeOnTrack(ProjectNode &project, const String &internalTrackId,
        float minBeat, float maxBeat, const Array<Note> &notesToSelect) const
    {
        if (!App::isWorkspaceInitialized())
        {
            return;
        }

        if (auto *piano = project.findTrackById<PianoTrackNode>(internalTrackId))
        {
            const auto &clips = piano->getPattern()->getClips();
            if (!clips.isEmpty())
            {
                project.setEditableScope(*clips.getUnchecked(0), false);
                if (auto *pr = dynamic_cast<PianoRoll *>(project.getLastFocusedRoll()))
                {
                    Detail::Visual::clampedZoomRoll(pr, minBeat, maxBeat);
                    if (!notesToSelect.isEmpty())
                    {
                        pr->selectEvents(notesToSelect, true);
                    }
                }
            }
        }
    }

    void VisualDriver::followPlayhead(ProjectNode &project) const
    {
        if (!this->enabled || !App::isWorkspaceInitialized())
        {
            return;
        }
        if (auto *roll = project.getLastFocusedRoll())
        {
            roll->startFollowingPlayhead();
        }
    }
}
