// Minimal JSON for the auction house plugin: just enough to parse the Pi
// server's sync payload and emit request bodies. Recursive descent, no
// exceptions, fixed depth cap, heap nodes freed by destruction.
#pragma once
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace ahjson {

enum class Type : std::uint8_t { Null, Bool, Number, String, Array, Object };

struct Value {
	Type type = Type::Null;
	bool boolean = false;
	long long number = 0;
	std::string text;
	std::vector<Value> items;
	std::vector<std::pair<std::string, Value>> members;

	const Value* Find(const char* key) const {
		if (type != Type::Object) return nullptr;
		for (const auto& member : members) {
			if (member.first == key) return &member.second;
		}
		return nullptr;
	}

	bool AsText(std::string& out) const {
		if (type != Type::String) return false;
		out = text;
		return true;
	}

	bool AsInt(long long& out) const {
		if (type != Type::Number) return false;
		out = number;
		return true;
	}
};

class Parser {
public:
	static bool Parse(const char* data, std::size_t size, Value& out) {
		Parser parser(data, size);
		parser.SkipWhitespace();
		if (!parser.ParseValue(out, 0)) return false;
		parser.SkipWhitespace();
		return parser.pos_ >= parser.size_;
	}

private:
	Parser(const char* data, std::size_t size) : data_(data), size_(size) {}

	const char* data_;
	std::size_t size_;
	std::size_t pos_ = 0;

	void SkipWhitespace() {
		while (pos_ < size_ && (data_[pos_] == ' ' || data_[pos_] == '\t' || data_[pos_] == '\n' || data_[pos_] == '\r')) ++pos_;
	}

	bool Consume(char expected) {
		SkipWhitespace();
		if (pos_ < size_ && data_[pos_] == expected) {
			++pos_;
			return true;
		}
		return false;
	}

	bool Peek(char& c) {
		SkipWhitespace();
		if (pos_ >= size_) return false;
		c = data_[pos_];
		return true;
	}

	static constexpr int kMaxDepth = 32;

	bool ParseValue(Value& out, int depth) {
		if (depth > kMaxDepth) return false;
		char c = 0;
		if (!Peek(c)) return false;
		switch (c) {
			case '{': return ParseObject(out, depth);
			case '[': return ParseArray(out, depth);
			case '"': out.type = Type::String; return ParseString(out.text);
			case 't': case 'f': return ParseBool(out);
			case 'n': return ParseNull(out);
			default: return ParseNumber(out);
		}
	}

	bool ParseObject(Value& out, int depth) {
		out = Value {};
		out.type = Type::Object;
		if (!Consume('{')) return false;
		char c = 0;
		if (!Peek(c)) return false;
		if (c == '}') { ++pos_; return true; }
		while (true) {
			std::string key;
			if (!Peek(c) || c != '"' || !ParseString(key)) return false;
			if (!Consume(':')) return false;
			Value value;
			if (!ParseValue(value, depth + 1)) return false;
			out.members.emplace_back(std::move(key), std::move(value));
			if (!Peek(c)) return false;
			if (c == ',') { ++pos_; continue; }
			if (c == '}') { ++pos_; return true; }
			return false;
		}
	}

	bool ParseArray(Value& out, int depth) {
		out = Value {};
		out.type = Type::Array;
		if (!Consume('[')) return false;
		char c = 0;
		if (!Peek(c)) return false;
		if (c == ']') { ++pos_; return true; }
		while (true) {
			Value value;
			if (!ParseValue(value, depth + 1)) return false;
			out.items.push_back(std::move(value));
			if (!Peek(c)) return false;
			if (c == ',') { ++pos_; continue; }
			if (c == ']') { ++pos_; return true; }
			return false;
		}
	}

	bool ParseString(std::string& out) {
		if (!Consume('"')) return false;
		out.clear();
		while (pos_ < size_) {
			const char c = data_[pos_++];
			if (c == '"') return true;
			if (c != '\\') {
				out.push_back(c);
				continue;
			}
			if (pos_ >= size_) return false;
			const char escape = data_[pos_++];
			switch (escape) {
				case '"': out.push_back('"'); break;
				case '\\': out.push_back('\\'); break;
				case '/': out.push_back('/'); break;
				case 'b': out.push_back('\b'); break;
				case 'f': out.push_back('\f'); break;
				case 'n': out.push_back('\n'); break;
				case 'r': out.push_back('\r'); break;
				case 't': out.push_back('\t'); break;
				case 'u': {
					if (pos_ + 4 > size_) return false;
					char* end = nullptr;
					const long code = std::strtol(std::string(data_ + pos_, 4).c_str(), &end, 16);
					if (end == nullptr || *end != 0 || code < 0) return false;
					pos_ += 4;
					AppendUtf8(out, static_cast<unsigned>(code));
					break;
				}
				default: return false;
			}
		}
		return false;
	}

	static void AppendUtf8(std::string& out, unsigned code) {
		if (code < 0x80) {
			out.push_back(static_cast<char>(code));
		} else if (code < 0x800) {
			out.push_back(static_cast<char>(0xC0 | (code >> 6)));
			out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
		} else {
			out.push_back(static_cast<char>(0xE0 | (code >> 12)));
			out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
			out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
		}
	}

	bool ParseBool(Value& out) {
		if (pos_ + 4 <= size_ && std::memcmp(data_ + pos_, "true", 4) == 0) {
			pos_ += 4;
			out.type = Type::Bool;
			out.boolean = true;
			return true;
		}
		if (pos_ + 5 <= size_ && std::memcmp(data_ + pos_, "false", 5) == 0) {
			pos_ += 5;
			out.type = Type::Bool;
			out.boolean = false;
			return true;
		}
		return false;
	}

	bool ParseNull(Value& out) {
		if (pos_ + 4 <= size_ && std::memcmp(data_ + pos_, "null", 4) == 0) {
			pos_ += 4;
			out = Value {};
			return true;
		}
		return false;
	}

	bool ParseNumber(Value& out) {
		SkipWhitespace();
		char* end = nullptr;
		const long long value = std::strtoll(data_ + pos_, &end, 10);
		if (end == data_ + pos_) return false;
		pos_ = static_cast<std::size_t>(end - data_);
		out.type = Type::Number;
		out.number = value;
		return true;
	}
};

// -- writing ----------------------------------------------------------------

inline void AppendEscaped(std::string& out, const char* text) {
	out.push_back('"');
	for (const char* p = text; *p != 0; ++p) {
		const unsigned char c = static_cast<unsigned char>(*p);
		switch (c) {
			case '"': out += "\\\""; break;
			case '\\': out += "\\\\"; break;
			case '\b': out += "\\b"; break;
			case '\f': out += "\\f"; break;
			case '\n': out += "\\n"; break;
			case '\r': out += "\\r"; break;
			case '\t': out += "\\t"; break;
			default:
				if (c < 0x20) {
					char escape[7];
					std::snprintf(escape, sizeof(escape), "\\u%04x", c);
					out += escape;
				} else {
					out.push_back(static_cast<char>(c));
				}
		}
	}
	out.push_back('"');
}

inline void AppendInt(std::string& out, long long value) {
	char buffer[24];
	std::snprintf(buffer, sizeof(buffer), "%lld", value);
	out += buffer;
}

} // namespace ahjson
