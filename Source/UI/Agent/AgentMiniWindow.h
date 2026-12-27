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

#include "AgentRunner.h"

class AgentMiniWindow final : public DocumentWindow
{
public:

    explicit AgentMiniWindow(AgentEngine::AgentRunner &runner);
    ~AgentMiniWindow() override;

    void closeButtonPressed() override;
    void refreshUndoState();

private:

    class ContentComponent;
    ContentComponent *content = nullptr;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AgentMiniWindow)
};
