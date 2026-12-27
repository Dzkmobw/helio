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
#include "ToolRegistry.h"

namespace AgentEngine::Detail::Registry
{
    inline bool matchesSchemaType(const var &val, const String &expectedType)
    {
        if (expectedType == "object")  return val.isObject();
        if (expectedType == "array")   return val.isArray();
        if (expectedType == "string")  return val.isString();
        if (expectedType == "boolean") return val.isBool();
        if (expectedType == "integer") return val.isInt() || val.isInt64();
        if (expectedType == "number")  return val.isInt() || val.isInt64() || val.isDouble();
        return true;
    }
}

namespace AgentEngine
{
    void ToolRegistry::registerTool(AgentTool tool)
    {
        for (int i = 0; i < this->tools.size(); ++i)
        {
            if (this->tools.getReference(i).name == tool.name)
            {
                this->tools.set(i, std::move(tool));
                return;
            }
        }
        this->tools.add(std::move(tool));
    }

    const AgentTool *ToolRegistry::findTool(const String &name) const
    {
        for (const auto &t : this->tools)
        {
            if (t.name == name)
            {
                return &t;
            }
        }
        return nullptr;
    }

    var ToolRegistry::exportToolSchemas() const
    {
        Array<var> result;
        for (const auto &t : this->tools)
        {
            auto *obj = new DynamicObject();
            obj->setProperty("name", t.name);
            obj->setProperty("description", t.description);
            obj->setProperty("input_schema", t.inputSchema);
            result.add(var(obj));
        }
        return result;
    }

    bool ToolRegistry::validateInput(const var &schema, const var &input, String &outError)
    {
        auto *schemaObj = schema.getDynamicObject();
        if (schemaObj == nullptr)
        {
            return true;
        }

        const String rootType = schemaObj->getProperty("type").toString();
        if (rootType == "object" && !input.isVoid() && !input.isObject())
        {
            outError = "tool input must be a JSON object";
            return false;
        }

        auto *inputObj = input.getDynamicObject();
        if (const auto *required = schemaObj->getProperty("required").getArray())
        {
            for (const auto &req : *required)
            {
                const String key = req.toString();
                if (inputObj == nullptr || !inputObj->hasProperty(key) || inputObj->getProperty(key).isVoid())
                {
                    outError = "missing required parameter '" + key + "'";
                    return false;
                }
            }
        }

        if (auto *propsObj = schemaObj->getProperty("properties").getDynamicObject())
        {
            if (inputObj != nullptr)
            {
                for (const auto &prop : inputObj->getProperties())
                {
                    const auto key = prop.name.toString();
                    if (!propsObj->hasProperty(key))
                    {
                        continue;
                    }
                    if (auto *propSchema = propsObj->getProperty(key).getDynamicObject())
                    {
                        const String expectedType = propSchema->getProperty("type").toString();
                        if (expectedType.isNotEmpty() && !prop.value.isVoid() &&
                            !Detail::Registry::matchesSchemaType(prop.value, expectedType))
                        {
                            outError = "parameter '" + key + "' must be of type '" + expectedType + "'";
                            return false;
                        }
                    }
                }
            }
        }

        return true;
    }

    AgentToolResult ToolRegistry::execute(const String &name, const var &input, AgentToolContext &context) const
    {
        const double startMs = Time::getMillisecondCounterHiRes();

        const auto *tool = this->findTool(name);
        if (tool == nullptr)
        {
            auto err = AgentToolResult::error("unknown tool '" + name + "'");
            err.durationMs = Time::getMillisecondCounterHiRes() - startMs;
            return err;
        }

        String validationError;
        if (!validateInput(tool->inputSchema, input, validationError))
        {
            auto err = AgentToolResult::error(validationError);
            err.durationMs = Time::getMillisecondCounterHiRes() - startMs;
            return err;
        }

        context.changeRecorder.reset();
        AgentToolResult result;
        {
            ScopedChangeRecording recording(context.changeRecorder, context.project);
            result = tool->run(input, context);
        }

        result.changes = context.changeRecorder.getSummary();

        if (!result.isError &&
            (tool->kind == AgentTool::Kind::Write || tool->kind == AgentTool::Kind::Destructive))
        {
            const bool prevEnabled = context.visualDriver.enabled;
            context.visualDriver.enabled = context.settings.followView;
            context.visualDriver.followChanges(context.project, result.changes);
            context.visualDriver.enabled = prevEnabled;
        }

        result.durationMs = Time::getMillisecondCounterHiRes() - startMs;
        return result;
    }
}
