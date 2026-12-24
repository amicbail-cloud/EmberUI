#pragma once

namespace json
{
	inline std::string Str(std::string_view a_text)
	{
		std::string out = "\"";
		for (const char c : a_text) {
			switch (c) {
			case '"':
				out += "\\\"";
				break;
			case '\\':
				out += "\\\\";
				break;
			case '<':
				out += "&lt;";  // the view inserts text as HTML
				break;
			case '>':
				out += "&gt;";
				break;
			default:
				if (static_cast<unsigned char>(c) < 0x20) {
					out += ' ';
				} else {
					out += c;
				}
			}
		}
		return out + "\"";
	}

	inline std::string Num(float a_value)
	{
		return std::isfinite(a_value) ? std::format("{:.3f}", a_value) : std::string("0");
	}

	inline const char* Bool(bool a_value) { return a_value ? "true" : "false"; }
}
