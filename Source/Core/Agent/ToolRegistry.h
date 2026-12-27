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

#include "AgentTool.h"

namespace AgentEngine
{
    class ToolRegistry final
    {
    public:

        ToolRegistry() = default;

        void registerTool(AgentTool tool);
        void registerCoreTools();

        const AgentTool *findTool(const String &name) const;
        const Array<AgentTool> &getTools() const noexcept { return this->tools; }

        // Returns JSON-schema compatible definitions array for LLM tool declarations.
        var exportToolSchemas() const;

        // Validates required fields/types against inputSchema, runs inside ChangeRecorder,
        // triggers VisualDriver on write tools, and records execution durationMs.
        AgentToolResult execute(const String &name, const var &input, AgentToolContext &context) const;

        static bool validateInput(const var &schema, const var &input, String &outError);

    private:

        Array<AgentTool> tools;
    };
}
