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

#include "UndoActionIDs.h"

namespace AgentEngine
{
    // Groups all undoable actions within one logical turn into a single UndoStack
    // transaction identified by (1LL << 40) | turnSequenceNumber.
    class TurnManager final
    {
    public:

        static constexpr UndoActionId turnIdBase = (int64(1) << 40);

        TurnManager() = default;

        UndoActionId beginTurn(ProjectNode &project);
        void markTurnModified() noexcept;
        bool endTurn(ProjectNode &project, bool hasChanges);

        bool isTurnActive() const noexcept { return this->active; }
        UndoActionId getActiveTurnId() const noexcept { return this->activeTurnId; }
        UndoActionId getLastCompletedTurnId() const noexcept { return this->lastCompletedTurnId; }

        bool canUndoTurn(const ProjectNode &project, UndoActionId turnId) const;
        bool undoTurn(ProjectNode &project, UndoActionId turnId) const;

    private:

        int64 nextTurnSeq = 1;
        bool active = false;
        bool modifiedInTurn = false;
        UndoActionId activeTurnId = UndoActionIDs::None;
        UndoActionId lastCompletedTurnId = UndoActionIDs::None;
    };
}
