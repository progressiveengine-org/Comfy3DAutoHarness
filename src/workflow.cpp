// SPDX-License-Identifier: AGPL-3.0-only
#include "workflow.hpp"

#include <fstream>
#include <sstream>
#include <stdexcept>

namespace comfy3d {
namespace {

void scan_placeholders(const JsonValue& val, std::set<std::string>& out) {
    if (val.is_string()) {
        const std::string& s = val.as_string();
        size_t pos = 0;
        while ((pos = s.find("{{", pos)) != std::string::npos) {
            size_t end = s.find("}}", pos + 2);
            if (end == std::string::npos) break;
            out.insert(s.substr(pos + 2, end - (pos + 2)));
            pos = end + 2;
        }
    } else if (val.is_array()) {
        for (const auto& item : val.as_array()) scan_placeholders(item, out);
    } else if (val.is_object()) {
        for (const auto& [k, v] : val.as_object()) scan_placeholders(v, out);
    }
}

JsonValue substitute_recursive(
    const JsonValue& val,
    const std::map<std::string, std::string>& string_vars,
    const std::map<std::string, int64_t>& int_vars
) {
    if (val.is_string()) {
        const std::string& s = val.as_string();
        if (s.size() > 4 && s.substr(0, 2) == "{{" && s.substr(s.size() - 2) == "}}") {
            std::string key = s.substr(2, s.size() - 4);
            auto it_i = int_vars.find(key);
            if (it_i != int_vars.end()) {
                return JsonValue(it_i->second);
            }
            auto it_s = string_vars.find(key);
            if (it_s != string_vars.end()) {
                return JsonValue(it_s->second);
            }
        }
        std::string out = s;
        for (const auto& [k, v] : string_vars) {
            std::string needle = "{{" + k + "}}";
            size_t pos = 0;
            while ((pos = out.find(needle, pos)) != std::string::npos) {
                out.replace(pos, needle.size(), v);
                pos += v.size();
            }
        }
        for (const auto& [k, v] : int_vars) {
            std::string needle = "{{" + k + "}}";
            std::string rep = std::to_string(v);
            size_t pos = 0;
            while ((pos = out.find(needle, pos)) != std::string::npos) {
                out.replace(pos, needle.size(), rep);
                pos += rep.size();
            }
        }
        return JsonValue(out);
    }
    if (val.is_array()) {
        JsonValue::Array arr;
        arr.reserve(val.as_array().size());
        for (const auto& item : val.as_array()) {
            arr.push_back(substitute_recursive(item, string_vars, int_vars));
        }
        return JsonValue(std::move(arr));
    }
    if (val.is_object()) {
        JsonValue::Object obj;
        for (const auto& [k, v] : val.as_object()) {
            obj.emplace(k, substitute_recursive(v, string_vars, int_vars));
        }
        return JsonValue(std::move(obj));
    }
    return val;
}

} // namespace

JsonValue load_workflow_template(const std::filesystem::path& path) {
    std::ifstream in(path);
    if (!in) {
        throw std::runtime_error("Cannot open workflow template: " + path.string());
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return JsonValue::parse(ss.str());
}

std::set<std::string> find_placeholders(const JsonValue& node) {
    std::set<std::string> out;
    scan_placeholders(node, out);
    return out;
}

JsonValue render_workflow(
    const JsonValue& tmpl,
    const std::map<std::string, std::string>& string_vars,
    const std::map<std::string, int64_t>& int_vars
) {
    return substitute_recursive(tmpl, string_vars, int_vars);
}

} // namespace comfy3d
