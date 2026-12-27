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
#include "TurnManager.h"
#include "ProjectNode.h"
#include "UndoStack.h"

namespace AgentEngine
{
    UndoActionId TurnManager::beginTurn(ProjectNode &project)
    {
        jassert(!this->active);
        this->active = true;
        this->modifiedInTurn = false;
        this->activeTurnId = turnIdBase | (this->nextTurnSeq++);
        project.checkpoint(this->activeTurnId);
        return this->activeTurnId;
    }

    void TurnManager::markTurnModified() noexcept
    {
        if (this->active)
        {
            this->modifiedInTurn = true;
        }
    }

    bool TurnManager::endTurn(ProjectNode &project, bool hasChanges)
    {
        if (!this->active)
        {
            return false;
        }

        const bool shouldMerge = hasChanges || this->modifiedInTurn;
        const UndoActionId turnId = this->activeTurnId;
        this->active = false;
        this->modifiedInTurn = false;
        this->activeTurnId = UndoActionIDs::None;

        if (!shouldMerge)
        {
            return false;
        }

        auto *undoStack = project.getUndoStack();
        if (undoStack == nullptr)
        {
            return false;
        }

        // Only merge if the transaction ID exists on the stack; avoid asserting
        // when the user cleared undo history mid-turn.
        if (undoStack->getUndoActionId() == turnId)
        {
            this->lastCompletedTurnId = turnId;
            return true;
        }

        // Walk safely via mergeTransactionsUpTo; if it merged or found the id, record completion.
        undoStack->mergeTransactionsUpTo(turnId);
        if (undoStack->getUndoActionId() == turnId)
        {
            this->lastCompletedTurnId = turnId;
            return true;
        }

        return false;
    }

    bool TurnManager::canUndoTurn(const ProjectNode &project, UndoActionId turnId) const
    {
        if (turnId == UndoActionIDs::None)
        {
            return false;
        }
        auto *undoStack = project.getUndoStack();
        return undoStack != nullptr &&
            undoStack->canUndo() &&
            undoStack->getUndoActionId() == turnId;
    }

    bool TurnManager::undoTurn(ProjectNode &project, UndoActionId turnId) const
    {
        if (!this->canUndoTurn(project, turnId))
        {
            return false;
        }
        return project.getUndoStack()->undo();
    }
}
