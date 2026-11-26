#pragma once

#include <string>

#include "common.h"

namespace gc {

std::string render_json(const Report& r);
std::string render_html(const Report& r);

std::string json_escape(const std::string& s);  // without surrounding quotes
std::string html_escape(const std::string& s);
std::string describe_reasons(long long reasons);  // "power cap, thermal" etc.

}  // namespace gc
