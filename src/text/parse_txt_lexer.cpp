// ecxx — parse_txt 词法/文本 helper（批 53 从 parse_txt.cpp 原样拆出）。
#include "text/parse_txt_internal.h"

namespace ecxx::text {

bool config_flag(const common::json::Value* value) {
    if (value == nullptr) return false;
    if (value->is_bool()) return value->as_bool();
    if (value->is_number()) return value->as_int64() != 0;
    if (value->is_string()) {
        const std::string& text = value->as_string();
        return text == "true" || text == "True" || text == "TRUE" ||
               text == "1";
    }
    return false;
}


bool is_block_tail_name(std::string_view name) {
    return name == "否则" || name == "如果结束" || name == "如果真结束" ||
           name == "判断" || name == "默认" || name == "判断结束" ||
           name == "计次循环尾" || name == "判断循环尾" ||
           name == "循环判断尾" || name == "变量循环尾";
}

// ---------- UTF-8 / 文件辅助 ----------

bool wide_space_at(std::string_view text, std::size_t pos, std::size_t& width) {
    return common::match_unicode_space_at(text, pos, width);
}

std::string path_from_utf8_bytes(const std::filesystem::path& path) {
    const std::u8string value = path.u8string();
    return std::string(reinterpret_cast<const char*>(value.data()), value.size());
}

std::filesystem::path path_from_utf8(std::string_view utf8) {
    std::u8string value;
    value.reserve(utf8.size());
    for (const char ch : utf8) {
        value.push_back(static_cast<char8_t>(static_cast<unsigned char>(ch)));
    }
    return std::filesystem::path(value);
}

common::Result<std::string> read_text_file(const std::filesystem::path& path) {
    auto bytes = common::read_all(path_from_utf8_bytes(path));
    if (!bytes.ok()) return bytes.status();
    const std::vector<std::uint8_t>& data = bytes.value();
    std::size_t begin = 0;
    if (data.size() >= 3 && data[0] == 0xEF && data[1] == 0xBB &&
        data[2] == 0xBF) {
        begin = 3;
    }
    std::string text;
    text.reserve(data.size() - begin);
    for (std::size_t i = begin; i < data.size(); ++i) {
        const char ch = static_cast<char>(data[i]);
        if (ch == '\r') {
            text.push_back('\n');
            if (i + 1 < data.size() && data[i + 1] == '\n') ++i;
        } else {
            text.push_back(ch);
        }
    }
    return text;
}

std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> lines;
    std::size_t start = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '\n') continue;
        lines.push_back(text.substr(start, i - start));
        start = i + 1;
    }
    if (start < text.size()) lines.push_back(text.substr(start));
    if (!text.empty() && text.back() == '\n') {
        // 末尾换行不产生额外空行（与 C++ getline 一致）。
    }
    return lines;
}

// 先当前目录文件（按 UTF-8 文件名），再子目录（同样排序），递归。
common::Status collect_entries(const std::filesystem::path& directory,
                               const std::string& prefix, bool recursive,
                               const std::function<bool(std::string_view)>& keep,
                               std::vector<FileEntry>& out) {
    std::error_code error;
    std::vector<std::filesystem::directory_entry> files;
    std::vector<std::filesystem::directory_entry> directories;
    std::filesystem::directory_iterator iterator(directory, error);
    if (error) return common::Status::failure("无法读取目录: " +
                                              path_from_utf8_bytes(directory));
    for (const auto& entry : iterator) {
        std::error_code type_error;
        if (entry.is_directory(type_error)) {
            directories.push_back(entry);
        } else if (entry.is_regular_file(type_error)) {
            files.push_back(entry);
        }
    }
    const auto by_name = [](const std::filesystem::directory_entry& a,
                            const std::filesystem::directory_entry& b) {
        return path_from_utf8_bytes(a.path().filename()) <
               path_from_utf8_bytes(b.path().filename());
    };
    std::sort(files.begin(), files.end(), by_name);
    std::sort(directories.begin(), directories.end(), by_name);
    for (const auto& entry : files) {
        const std::string name = path_from_utf8_bytes(entry.path().filename());
        if (!keep(name)) continue;
        out.push_back({entry.path(), prefix + name});
    }
    if (!recursive) return {};
    for (const auto& entry : directories) {
        const std::string name = path_from_utf8_bytes(entry.path().filename());
        const common::Status status = collect_entries(
            entry.path(), prefix + name + "/", true, keep, out);
        if (!status.ok()) return status;
    }
    return {};
}

bool is_class_source_file(std::string_view relative) {
    return ends_with(relative, ".class.e.txt");
}

SourceFile slice_source_file(const SourceFile& file, std::size_t begin,
                             std::size_t end) {
    SourceFile part;
    part.relative = file.relative;
    part.file_id = file.file_id;
    const std::size_t line_count = file.lines.size();
    begin = std::min(begin, line_count);
    end = std::min(std::max(end, begin), line_count);
    part.line_base = file.line_base + static_cast<std::uint32_t>(begin);
    part.source_tail = end >= file.lines.size() && file.source_tail;
    part.lines.assign(file.lines.begin() + static_cast<std::ptrdiff_t>(begin),
                      file.lines.begin() + static_cast<std::ptrdiff_t>(end));
    if (file.line_offsets.size() >= end) {
        part.line_offsets.assign(
            file.line_offsets.begin() + static_cast<std::ptrdiff_t>(begin),
            file.line_offsets.begin() + static_cast<std::ptrdiff_t>(end));
    }
    return part;
}


std::uint32_t utf8_column_count(std::string_view text) {
    std::uint32_t columns = 0;
    for (std::size_t i = 0; i < text.size();) {
        i += std::min(utf8_char_length(static_cast<unsigned char>(text[i])),
                      text.size() - i);
        ++columns;
    }
    return columns;
}

// ---------- 分隔/引号/字段 ----------

bool quote_open_at(std::string_view text, std::size_t pos) {
    return pos + 3 <= text.size() &&
           static_cast<unsigned char>(text[pos]) == 0xE2 &&
           static_cast<unsigned char>(text[pos + 1]) == 0x80 &&
           static_cast<unsigned char>(text[pos + 2]) == 0x9C;
}

bool quote_close_at(std::string_view text, std::size_t pos) {
    return pos + 3 <= text.size() &&
           static_cast<unsigned char>(text[pos]) == 0xE2 &&
           static_cast<unsigned char>(text[pos + 1]) == 0x80 &&
           static_cast<unsigned char>(text[pos + 2]) == 0x9D;
}

std::string strip_outer_quotes(std::string_view text) {
    if (text.size() >= 2 && text.front() == '"' && text.back() == '"') {
        return std::string(text.substr(1, text.size() - 2));
    }
    if (text.size() >= 6 && quote_open_at(text, 0) &&
        quote_close_at(text, text.size() - 3)) {
        return std::string(text.substr(3, text.size() - 6));
    }
    return std::string(text);
}

std::vector<std::string> split_fields(std::string_view text) {
    std::vector<std::string> fields;
    std::string current;
    bool in_ascii = false;
    bool in_full = false;
    for (std::size_t i = 0; i < text.size();) {
        if (!in_ascii && !in_full) {
            if (quote_open_at(text, i)) {
                in_full = true;
                current.append(text.substr(i, 3));
                i += 3;
                continue;
            }
            if (text[i] == '"') {
                in_ascii = true;
                current.push_back(text[i]);
                ++i;
                continue;
            }
            if (text[i] == ',') {
                fields.push_back(trim_copy(current));
                current.clear();
                ++i;
                continue;
            }
        } else if (in_ascii && text[i] == '"') {
            in_ascii = false;
            current.push_back(text[i]);
            ++i;
            continue;
        } else if (in_full && quote_close_at(text, i)) {
            in_full = false;
            current.append(text.substr(i, 3));
            i += 3;
            continue;
        }
        const std::size_t width = utf8_char_length(
            static_cast<unsigned char>(text[i]));
        current.append(text.substr(i, std::min(width, text.size() - i)));
        i += std::min(width, text.size() - i);
    }
    fields.push_back(trim_copy(current));
    return fields;
}

std::string field_join(const std::vector<std::string>& fields,
                       std::size_t from) {
    std::string result;
    for (std::size_t i = from; i < fields.size(); ++i) {
        if (i != from) result += ", ";
        result += fields[i];
    }
    return result;
}

bool is_all_digits(std::string_view text) {
    if (text.empty()) return false;
    for (const char ch : text) {
        if (ch < '0' || ch > '9') return false;
    }
    return true;
}

// `.参数` 第 4 字段的两种方言：
//   e2txt 1.2 : `名, 类型, 修饰, 备注`（数组由第 3 字段的“数组”表达）
//   ecxx emit : `名, 类型, 修饰, "维数", 备注`（维数是带引号的数字/逗号列表）
// 只有后者按维数解析，否则备注会被当成维数 → 参数误标数组

bool is_quoted_dims(std::string_view field) {
    const std::string text = trim_copy(field);
    const bool ascii_quoted =
        text.size() >= 2 && text.front() == '"' && text.back() == '"';
    const bool full_quoted =
        text.size() >= 6 && quote_open_at(text, 0) &&
        quote_close_at(text, text.size() - 3);
    if (!ascii_quoted && !full_quoted) return false;
    const std::string inner = strip_outer_quotes(text);
    if (inner.empty()) return false;
    std::size_t start = 0;
    while (true) {
        const std::size_t comma = inner.find(',', start);
        const std::string_view part =
            comma == std::string::npos
                ? std::string_view(inner).substr(start)
                : std::string_view(inner).substr(start, comma - start);
        if (!is_all_digits(trim_copy(part))) return false;
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return true;
}


std::size_t find_statement_comment(std::string_view line) {
    bool in_ascii = false;
    bool in_full = false;
    for (std::size_t i = 0; i < line.size();) {
        if (!in_ascii && !in_full) {
            if (quote_open_at(line, i)) {
                in_full = true;
                i += 3;
                continue;
            }
            if (line[i] == '"') {
                in_ascii = true;
                ++i;
                continue;
            }
            if (line[i] == '\'') return i;
            i += std::min(utf8_char_length(static_cast<unsigned char>(line[i])),
                          line.size() - i);
            continue;
        }
        if (in_ascii && line[i] == '"') {
            in_ascii = false;
            ++i;
            continue;
        }
        if (in_full && quote_close_at(line, i)) {
            in_full = false;
            i += 3;
            continue;
        }
        ++i;
    }
    return std::string_view::npos;
}


std::size_t find_decl_comment(std::string_view line) {
    bool in_ascii = false;
    bool in_full = false;
    for (std::size_t i = 0; i < line.size();) {
        if (!in_ascii && !in_full) {
            if (quote_open_at(line, i)) {
                in_full = true;
                i += 3;
                continue;
            }
            if (line[i] == '"') {
                in_ascii = true;
                ++i;
                continue;
            }
            if (line[i] == '\'' &&
                (i == 0 || ascii_space(line[i - 1]))) {
                const std::size_t close = line.find('\'', i + 1);
                if (close == std::string_view::npos) return i;
                i = close + 1;
                continue;
            }
            i += std::min(utf8_char_length(static_cast<unsigned char>(line[i])),
                          line.size() - i);
            continue;
        }
        if (in_ascii && line[i] == '"') {
            in_ascii = false;
            ++i;
            continue;
        }
        if (in_full && quote_close_at(line, i)) {
            in_full = false;
            i += 3;
            continue;
        }
        ++i;
    }
    return std::string_view::npos;
}

std::string take_comment_text(std::string_view line, std::size_t comment_pos) {
    if (comment_pos == std::string_view::npos ||
        comment_pos >= line.size()) {
        return {};
    }
    return trim_copy(line.substr(comment_pos + 1));
}

std::string_view strip_decl_comment(std::string_view line) {
    const std::size_t position = find_decl_comment(line);
    return position == std::string_view::npos ? line : line.substr(0, position);
}

bool split_directive(std::string_view trimmed, Directive& directive) {
    if (trimmed.empty() || trimmed.front() != '.') return false;
    std::size_t i = 1;
    while (i < trimmed.size() &&
           !ascii_space(trimmed[i]) && trimmed[i] != '(') {
        ++i;
    }
    directive.name = std::string(trimmed.substr(1, i - 1));
    directive.rest = trimmed.substr(i);
    return true;
}


std::string_view extract_parens(std::string_view rest) {
    const std::size_t open = rest.find('(');
    if (open == std::string_view::npos) return trim(rest);
    int depth = 0;
    bool in_ascii = false;
    bool in_full = false;
    for (std::size_t i = open; i < rest.size(); ++i) {
        if (!in_ascii && !in_full) {
            if (quote_open_at(rest, i)) {
                in_full = true;
                i += 2;
                continue;
            }
            if (rest[i] == '"') {
                in_ascii = true;
                continue;
            }
            if (rest[i] == '(') {
                ++depth;
                continue;
            }
            if (rest[i] == ')') {
                --depth;
                if (depth == 0) {
                    return trim(rest.substr(open + 1, i - open - 1));
                }
            }
        } else if (in_ascii && rest[i] == '"') {
            in_ascii = false;
        } else if (in_full && quote_close_at(rest, i)) {
            in_full = false;
            i += 2;
        }
    }
    return trim(rest.substr(open + 1));
}

std::string read_leading_name(std::string_view text) {
    text = trim_left(text);
    std::size_t i = 0;
    while (i < text.size()) {
        const unsigned char byte = static_cast<unsigned char>(text[i]);
        if (byte < 0x80) {
            if (ascii_space(text[i]) || text[i] == '(') break;
            if (text[i] == '\'' || text[i] == '=' || text[i] == ',') break;
            ++i;
            continue;
        }
        i += std::min(utf8_char_length(byte), text.size() - i);
    }
    return std::string(text.substr(0, i));
}

bool match_operator(std::string_view text, std::size_t pos, std::uint32_t& op,
                    std::size_t& length) {
    for (const OperatorEntry& entry : kOperators) {
        if (pos + entry.text.size() <= text.size() &&
            text.substr(pos, entry.text.size()) == entry.text) {
            op = entry.op;
            length = entry.text.size();
            return true;
        }
    }
    switch (text[pos]) {
        case '=': op = 38; length = 1; return true;
        case '<': op = 40; length = 1; return true;
        case '>': op = 41; length = 1; return true;
        case '+': op = 19; length = 1; return true;
        case '-': op = 20; length = 1; return true;
        case '*': op = 15; length = 1; return true;
        case '/': op = 16; length = 1; return true;
        case '%': op = 18; length = 1; return true;
        default: break;
    }
    return false;
}

bool ascii_identifier_delimiter(char ch) {
    switch (ch) {
        case ' ':
        case '\t':
        case '\r':
        case '\n':
        case '(':
        case ')':
        case '[':
        case ']':
        case '{':
        case '}':
        case ',':
        case '.':
        case '=':
        case '+':
        case '-':
        case '*':
        case '/':
        case '%':
        case '<':
        case '>':
        case '#':
        case '&':
        case '"':
        case '\'':
        case '\\':
            return true;
        default:
            return false;
    }
}

std::vector<Token> tokenize(std::string_view source) {
    std::vector<Token> tokens;
    std::size_t pos = 0;
    const auto push = [&tokens](TokenKind kind, std::size_t begin,
                                std::size_t end) {
        Token token;
        token.kind = kind;
        token.begin = begin;
        token.end = end;
        tokens.push_back(std::move(token));
    };
    while (pos < source.size()) {
        if (ascii_space(source[pos])) {
            ++pos;
            continue;
        }
        std::size_t width = 0;
        if (wide_space_at(source, pos, width)) {
            pos += width;
            continue;
        }
        if (quote_open_at(source, pos)) {
            std::size_t end = pos + 3;
            std::string text;
            while (end < source.size()) {
                if (quote_close_at(source, end)) break;
                const std::size_t char_width = std::min(
                    utf8_char_length(static_cast<unsigned char>(source[end])),
                    source.size() - end);
                text.append(source.substr(end, char_width));
                end += char_width;
            }
            if (end < source.size()) end += 3;
            Token token;
            token.kind = TokenKind::Text;
            token.text = std::move(text);
            token.begin = pos;
            token.end = end;
            tokens.push_back(std::move(token));
            pos = end;
            continue;
        }
        if (source[pos] == '"') {
            std::size_t end = pos + 1;
            std::string text;
            while (end < source.size() && source[end] != '"') {
                text.push_back(source[end]);
                ++end;
            }
            if (end < source.size()) ++end;
            Token token;
            token.kind = TokenKind::Text;
            token.text = std::move(text);
            token.begin = pos;
            token.end = end;
            tokens.push_back(std::move(token));
            pos = end;
            continue;
        }
        if (source[pos] >= '0' && source[pos] <= '9') {
            std::size_t end = pos;
            while (end < source.size() && source[end] >= '0' &&
                   source[end] <= '9') {
                ++end;
            }
            if (end < source.size() && source[end] == '.') {
                ++end;
                while (end < source.size() && source[end] >= '0' &&
                       source[end] <= '9') {
                    ++end;
                }
            }
            if (end < source.size() && (source[end] == 'e' || source[end] == 'E')) {
                std::size_t exponent = end + 1;
                if (exponent < source.size() &&
                    (source[exponent] == '+' || source[exponent] == '-')) {
                    ++exponent;
                }
                if (exponent < source.size() && source[exponent] >= '0' &&
                    source[exponent] <= '9') {
                    end = exponent + 1;
                    while (end < source.size() && source[end] >= '0' &&
                           source[end] <= '9') {
                        ++end;
                    }
                }
            }
            Token token;
            token.kind = TokenKind::Number;
            token.text = std::string(source.substr(pos, end - pos));
            token.begin = pos;
            token.end = end;
            tokens.push_back(std::move(token));
            pos = end;
            continue;
        }
        std::uint32_t op = 0;
        std::size_t op_length = 0;
        if (match_operator(source, pos, op, op_length)) {
            Token token;
            token.kind = TokenKind::Operator;
            token.op = op;
            token.begin = pos;
            token.end = pos + op_length;
            tokens.push_back(std::move(token));
            pos += op_length;
            continue;
        }
        switch (source[pos]) {
            case '(': push(TokenKind::LParen, pos, pos + 1); ++pos; continue;
            case ')': push(TokenKind::RParen, pos, pos + 1); ++pos; continue;
            case '[': push(TokenKind::LBracket, pos, pos + 1); ++pos; continue;
            case ']': push(TokenKind::RBracket, pos, pos + 1); ++pos; continue;
            case '{': push(TokenKind::LBrace, pos, pos + 1); ++pos; continue;
            case '}': push(TokenKind::RBrace, pos, pos + 1); ++pos; continue;
            case ',': push(TokenKind::Comma, pos, pos + 1); ++pos; continue;
            case '.': push(TokenKind::Dot, pos, pos + 1); ++pos; continue;
            case '#': push(TokenKind::Hash, pos, pos + 1); ++pos; continue;
            case '&': push(TokenKind::Amp, pos, pos + 1); ++pos; continue;
            default: break;
        }
        // 标识符：按 UTF-8 码点消费，遇到分隔符/运算符停下。
        std::size_t end = pos;
        while (end < source.size()) {
            std::uint32_t ignored = 0;
            std::size_t ignored_length = 0;
            if (match_operator(source, end, ignored, ignored_length)) break;
            const unsigned char byte = static_cast<unsigned char>(source[end]);
            if (byte < 0x80 && ascii_identifier_delimiter(source[end])) break;
            if (quote_open_at(source, end)) break;
            if (byte < 0x80) {
                ++end;
            } else {
                end += std::min(utf8_char_length(byte), source.size() - end);
            }
        }
        if (end == pos) {
            // 未知单字节（例如孤立反斜杠）：跳过，避免死循环。
            ++pos;
            continue;
        }
        Token token;
        token.kind = TokenKind::Identifier;
        token.text = std::string(source.substr(pos, end - pos));
        token.begin = pos;
        token.end = end;
        tokens.push_back(std::move(token));
        pos = end;
    }
    Token end_token;
    end_token.kind = TokenKind::End;
    end_token.begin = source.size();
    end_token.end = source.size();
    tokens.push_back(std::move(end_token));
    return tokens;
}

// ---------- 日期 ----------

std::int64_t days_from_civil(int y, unsigned m, unsigned d) {
    y -= m <= 2;
    const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const int adjusted_month = static_cast<int>(m) + (m > 2 ? -3 : 9);
    const unsigned doy =
        static_cast<unsigned>((153 * adjusted_month + 2) / 5 + d - 1);
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<std::int64_t>(doe) - 719468;
}

bool read_date_part(std::string_view inner, std::size_t& pos,
                    std::string_view unit, int& value) {
    const std::size_t end = inner.find(unit, pos);
    if (end == std::string_view::npos) return false;
    const std::string_view digits = inner.substr(pos, end - pos);
    if (!is_all_digits(digits)) return false;
    value = std::atoi(std::string(digits).c_str());
    pos = end + unit.size();
    return true;
}

bool parse_date_literal(std::string_view inner, double& out) {
    std::size_t pos = 0;
    int year = 0;
    int month = 0;
    int day = 0;
    int hour = 0;
    int minute = 0;
    int second = 0;
    if (!read_date_part(inner, pos, "年", year)) return false;
    if (!read_date_part(inner, pos, "月", month)) return false;
    if (!read_date_part(inner, pos, "日", day)) return false;
    if (pos < inner.size()) {
        if (!read_date_part(inner, pos, "时", hour)) return false;
        if (!read_date_part(inner, pos, "分", minute)) return false;
        if (!read_date_part(inner, pos, "秒", second)) return false;
    }
    if (pos != inner.size()) return false;
    const std::int64_t days =
        days_from_civil(year, static_cast<unsigned>(month),
                        static_cast<unsigned>(day)) -
        days_from_civil(1899, 12, 30);
    out = static_cast<double>(days) +
          (static_cast<double>(hour) * 3600.0 +
           static_cast<double>(minute) * 60.0 + static_cast<double>(second)) /
              86400.0;
    return true;
}

std::uint64_t double_bits(double value) {
    std::uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

// ---------- 项目解析 ----------

std::string loc_label(const ParseContext& ctx) {
    std::string text = ctx.file.empty() ? std::string("<project>") : ctx.file;
    text.push_back(':');
    text += std::to_string(ctx.line);
    text.push_back(':');
    text += std::to_string(ctx.column);
    return text;
}

std::string join_stops(const std::vector<std::string>& stops) {
    if (stops.empty()) return "顶层语句";
    std::string text;
    for (const std::string& stop : stops) {
        if (!text.empty()) text += " / ";
        text += ".";
        text += stop;
    }
    return text;
}

bool parse_explicit_bracket_tag(std::string_view inner, bool& is_member,
                                bool& is_dll, std::uint32_t& tag) {
    is_member = false;
    is_dll = false;
    std::string_view digits;
    bool decimal = false;
    if (inner.size() > 4 && inner.substr(0, 4) == "TAG:") {
        digits = inner.substr(4);
    } else if (inner.size() > 7 && inner.substr(0, 7) == "成员:") {
        // "成员:" 是 7 个 UTF-8 字节（成 3 + 员 3 + ':' 1）；旧代码用
        // substr(0,5) 永远不匹配，导致 `收.[成员:TAG]` 整句退化为文本行。
        digits = inner.substr(7);
        is_member = true;
    } else if (inner.size() > 4 && inner.substr(0, 4) == "DLL:") {
        // e2t 对 DLL 表外的引用输出 `[DLL:<u32 十进制>]`。
        digits = inner.substr(4);
        is_dll = true;
        decimal = true;
    } else {
        return false;
    }
    if (digits.empty()) return false;
    if (decimal) {
        if (digits.size() > 10) return false;  // u32 十进制最多 10 位。
        std::uint64_t value = 0;
        for (const char ch : digits) {
            if (ch < '0' || ch > '9') return false;
            value = value * 10 + static_cast<std::uint64_t>(ch - '0');
            if (value > 0xFFFFFFFFull) return false;
        }
        const std::uint32_t resolved = static_cast<std::uint32_t>(value);
        if ((resolved >> 24) != 0x0Au) return false;
        tag = resolved;
        return true;
    }
    if (digits.size() > 8) return false;
    std::uint32_t value = 0;
    for (const char ch : digits) {
        std::uint32_t nibble = 0;
        if (ch >= '0' && ch <= '9') {
            nibble = static_cast<std::uint32_t>(ch - '0');
        } else if (ch >= 'a' && ch <= 'f') {
            nibble = static_cast<std::uint32_t>(ch - 'a') + 10u;
        } else if (ch >= 'A' && ch <= 'F') {
            nibble = static_cast<std::uint32_t>(ch - 'A') + 10u;
        } else {
            return false;
        }
        value = (value << 4) | nibble;
    }
    tag = value;
    return true;
}

}  // namespace ecxx::text
