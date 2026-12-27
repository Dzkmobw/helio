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

#include "PianoSequence.h"

namespace AgentEngine
{
    // Adapter allowing SequencerOperations to transform an arbitrary subset
    // of notes from a single PianoSequence without touching the UI Lasso.
    class NoteSubset final : public NoteListBase
    {
    public:

        explicit NoteSubset(Array<Note> notesToWrap) :
            notes(std::move(notesToWrap)),
            transactionSalt(Random::getSystemRandom().nextInt64()) {}

        int size() const noexcept override
        {
            return this->notes.size();
        }

        const Note &getNoteUnchecked(int i) const override
        {
            return this->notes.getReference(i);
        }

        UndoActionId generateTransactionId(int actionId) const override
        {
            return static_cast<UndoActionId>(actionId) + this->transactionSalt;
        }

        const Array<Note> &getNotes() const noexcept
        {
            return this->notes;
        }

    private:

        Array<Note> notes;
        int64 transactionSalt = 0;
    };
}
