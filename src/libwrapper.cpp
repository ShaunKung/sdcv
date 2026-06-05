/*
 * This file part of sdcv - console version of Stardict program
 * http://sdcv.sourceforge.net
 * Copyright (C) 2005-2006 Evgeniy <dushistov@mail.ru>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Library General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include <cstring>
#include <cstdio> //for popen
#include <map>
#include <memory>
#include <vector>

#include <glib/gi18n.h>

#include "utils.hpp"

#include "libwrapper.hpp"

static const char ESC_BLUE[] = "\033[0;34m";
static const char ESC_END[] = "\033[0m";
static const char ESC_BOLD[] = "\033[1m";
static const char ESC_ITALIC[] = "\033[3m";
static const char ESC_LIGHT_GRAY[] = "\033[0;37m";
static const char ESC_GREEN[] = "\033[0;32m";

static const char *SEARCH_TERM_VISFMT = ESC_BOLD;
static const char *NAME_OF_DICT_VISFMT = ESC_BLUE;
static const char *TRANSCRIPTION_VISFMT = ESC_BOLD;
static const char *EXAMPLE_VISFMT = ESC_LIGHT_GRAY;
static const char *KREF_VISFMT = ESC_BOLD;
static const char *ABR_VISFMT = ESC_GREEN;

static std::string ascii_lower(std::string str)
{
    for (char &ch : str)
        ch = g_ascii_tolower(ch);
    return str;
}

static void strip_trailing_inline_space(std::string &str)
{
    while (!str.empty() && (str.back() == ' ' || str.back() == '\t' || str.back() == '\r'))
        str.pop_back();
}

static void append_newline(std::string &str)
{
    strip_trailing_inline_space(str);
    if (!str.empty() && str.back() != '\n')
        str += '\n';
}

static bool append_unicode(std::string &str, guint32 codepoint)
{
    if (codepoint == 0xa0) {
        str += ' ';
        return true;
    }
    if (!g_unichar_validate(codepoint))
        return false;

    gchar buf[6];
    const gint len = g_unichar_to_utf8(codepoint, buf);
    str.append(buf, len);
    return true;
}

static bool parse_numeric_entity(const std::string &entity, guint32 &codepoint)
{
    if (entity.size() < 2 || entity[0] != '#')
        return false;

    guint32 value = 0;
    size_t pos = 1;
    const bool hex = pos < entity.size() && (entity[pos] == 'x' || entity[pos] == 'X');
    if (hex)
        ++pos;
    if (pos == entity.size())
        return false;

    for (; pos < entity.size(); ++pos) {
        gint digit;
        if (hex) {
            digit = g_ascii_xdigit_value(entity[pos]);
            if (digit < 0)
                return false;
            value = value * 16 + digit;
        } else {
            if (!g_ascii_isdigit(entity[pos]))
                return false;
            value = value * 10 + (entity[pos] - '0');
        }
    }

    codepoint = value;
    return true;
}

static size_t append_html_entity(const char *p, std::string &res)
{
    const char *semi = nullptr;
    for (const char *q = p + 1; *q && q - p <= 32; ++q) {
        if (*q == ';') {
            semi = q;
            break;
        }
    }
    if (!semi)
        return 0;

    const std::string entity = ascii_lower(std::string(p + 1, semi - p - 1));
    guint32 codepoint;
    if (parse_numeric_entity(entity, codepoint)) {
        if (!append_unicode(res, codepoint))
            return 0;
        return semi - p + 1;
    }

    static const std::map<std::string, const char *> entities = {
        { "amp", "&" },
        { "apos", "'" },
        { "bull", "*" },
        { "copy", "(c)" },
        { "emsp", " " },
        { "ensp", " " },
        { "gt", ">" },
        { "hellip", "..." },
        { "laquo", "\"" },
        { "ldquo", "\"" },
        { "lsaquo", "'" },
        { "lsquo", "'" },
        { "lt", "<" },
        { "mdash", "-" },
        { "middot", "." },
        { "nbsp", " " },
        { "ndash", "-" },
        { "quot", "\"" },
        { "raquo", "\"" },
        { "rdquo", "\"" },
        { "reg", "(R)" },
        { "rsaquo", "'" },
        { "rsquo", "'" },
        { "thinsp", " " },
        { "trade", "(TM)" },
    };

    const auto found = entities.find(entity);
    if (found == entities.end())
        return 0;

    res += found->second;
    return semi - p + 1;
}

static std::string trim_ascii(const std::string &str)
{
    size_t begin = 0;
    size_t end = str.size();
    while (begin < end && g_ascii_isspace(str[begin]))
        ++begin;
    while (end > begin && g_ascii_isspace(str[end - 1]))
        --end;
    return str.substr(begin, end - begin);
}

static bool parse_hex_byte(const std::string &str, size_t pos, gint &value)
{
    if (pos + 1 >= str.size())
        return false;

    const gint high = g_ascii_xdigit_value(str[pos]);
    const gint low = g_ascii_xdigit_value(str[pos + 1]);
    if (high < 0 || low < 0)
        return false;

    value = high * 16 + low;
    return true;
}

static const char *html_color_sgr_code(const std::string &value)
{
    std::string color = trim_ascii(ascii_lower(value));
    if (color.size() >= 2 && ((color.front() == '\'' && color.back() == '\'') || (color.front() == '"' && color.back() == '"')))
        color = trim_ascii(color.substr(1, color.size() - 2));

    if (color == "blue" || color == "navy" || color == "#000080" || color == "#000090" || color == "#0000cc" || color == "#0000ff")
        return "34";
    if (color == "green" || color == "#007000" || color == "#008000" || color == "#009100" || color == "#00ff00")
        return "32";
    if (color == "red" || color == "maroon" || color == "#800000" || color == "#ff0000")
        return "31";
    if (color == "gray" || color == "grey" || color == "silver" || color == "#808080" || color == "#909090" || color == "#c0c0c0")
        return "37";
    if (color == "yellow" || color == "#ffff00")
        return "33";
    if (color == "magenta" || color == "purple" || color == "#800080" || color == "#ff00ff")
        return "35";
    if (color == "cyan" || color == "aqua" || color == "#00ffff")
        return "36";

    if (color.size() == 7 && color[0] == '#') {
        gint red, green, blue;
        if (!parse_hex_byte(color, 1, red) || !parse_hex_byte(color, 3, green) || !parse_hex_byte(color, 5, blue))
            return nullptr;
        if (red == 0 && green == 0 && blue == 0)
            return nullptr;

        const gint max = red > green ? (red > blue ? red : blue) : (green > blue ? green : blue);
        const gint min = red < green ? (red < blue ? red : blue) : (green < blue ? green : blue);
        if (max - min <= 32)
            return max >= 96 ? "37" : nullptr;
        if (red >= green && red >= blue)
            return green > 160 ? "33" : "31";
        if (green >= red && green >= blue)
            return blue > 160 ? "36" : "32";
        return red > 160 ? "35" : "34";
    }

    return nullptr;
}

static std::string html_attribute_value(const std::string &tag, const char *attr)
{
    const std::string lower_tag = ascii_lower(tag);
    const std::string lower_attr = ascii_lower(attr);
    size_t pos = 0;
    while ((pos = lower_tag.find(lower_attr, pos)) != std::string::npos) {
        if (pos > 0 && (g_ascii_isalnum(lower_tag[pos - 1]) || lower_tag[pos - 1] == '-' || lower_tag[pos - 1] == ':')) {
            pos += lower_attr.size();
            continue;
        }

        size_t value_begin = pos + lower_attr.size();
        while (value_begin < tag.size() && g_ascii_isspace(tag[value_begin]))
            ++value_begin;
        if (value_begin >= tag.size() || tag[value_begin] != '=') {
            pos += lower_attr.size();
            continue;
        }

        ++value_begin;
        while (value_begin < tag.size() && g_ascii_isspace(tag[value_begin]))
            ++value_begin;
        if (value_begin >= tag.size())
            return "";

        if (tag[value_begin] == '\'' || tag[value_begin] == '"') {
            const char quote = tag[value_begin++];
            const size_t value_end = tag.find(quote, value_begin);
            return value_end == std::string::npos ? tag.substr(value_begin) : tag.substr(value_begin, value_end - value_begin);
        }

        size_t value_end = value_begin;
        while (value_end < tag.size() && !g_ascii_isspace(tag[value_end]))
            ++value_end;
        return tag.substr(value_begin, value_end - value_begin);
    }

    return "";
}

static std::string html_style_color(const std::string &style)
{
    const std::string lower_style = ascii_lower(style);
    size_t pos = 0;
    while ((pos = lower_style.find("color", pos)) != std::string::npos) {
        if (pos > 0 && (g_ascii_isalnum(lower_style[pos - 1]) || lower_style[pos - 1] == '-')) {
            pos += sizeof("color") - 1;
            continue;
        }

        size_t value_begin = pos + sizeof("color") - 1;
        while (value_begin < style.size() && g_ascii_isspace(style[value_begin]))
            ++value_begin;
        if (value_begin >= style.size() || style[value_begin] != ':') {
            pos += sizeof("color") - 1;
            continue;
        }

        ++value_begin;
        while (value_begin < style.size() && g_ascii_isspace(style[value_begin]))
            ++value_begin;
        size_t value_end = value_begin;
        while (value_end < style.size() && style[value_end] != ';')
            ++value_end;
        return style.substr(value_begin, value_end - value_begin);
    }

    return "";
}

enum HtmlStyleKind {
    HTML_STYLE_BOLD,
    HTML_STYLE_ITALIC,
    HTML_STYLE_FONT_COLOR,
    HTML_STYLE_SPAN_COLOR,
};

struct HtmlStyle {
    HtmlStyleKind kind;
    const char *color_code;
};

static bool remove_html_style(std::vector<HtmlStyle> &styles, HtmlStyleKind kind)
{
    for (auto it = styles.end(); it != styles.begin();) {
        --it;
        if (it->kind == kind) {
            styles.erase(it);
            return true;
        }
    }
    return false;
}

static void append_current_html_style(std::string &res, const std::vector<HtmlStyle> &styles)
{
    bool bold = false;
    bool italic = false;
    const char *color_code = nullptr;

    for (const HtmlStyle &style : styles) {
        switch (style.kind) {
        case HTML_STYLE_BOLD:
            bold = true;
            break;
        case HTML_STYLE_ITALIC:
            italic = true;
            break;
        case HTML_STYLE_FONT_COLOR:
        case HTML_STYLE_SPAN_COLOR:
            color_code = style.color_code;
            break;
        }
    }

    if (!bold && !italic && !color_code) {
        res += ESC_END;
        return;
    }

    res += "\033[0";
    if (color_code) {
        res += ";";
        res += color_code;
    }
    if (bold)
        res += ";1";
    if (italic)
        res += ";3";
    res += "m";
}

static std::string html_tag_name(const char *begin, const char *end, bool &closing)
{
    while (begin < end && g_ascii_isspace(*begin))
        ++begin;
    closing = begin < end && *begin == '/';
    if (closing)
        ++begin;
    while (begin < end && g_ascii_isspace(*begin))
        ++begin;

    const char *name_begin = begin;
    while (begin < end && (g_ascii_isalnum(*begin) || *begin == '-' || *begin == ':'))
        ++begin;

    return ascii_lower(std::string(name_begin, begin - name_begin));
}

static std::string html2text(const char *p, bool colorize_output)
{
    std::string res;
    std::vector<HtmlStyle> styles;
    for (; *p; ++p) {
        if (*p == '&') {
            const size_t consumed = append_html_entity(p, res);
            if (consumed) {
                p += consumed - 1;
                continue;
            }
        }

        if (static_cast<unsigned char>(p[0]) == 0xc2 && static_cast<unsigned char>(p[1]) == 0xa0) {
            res += ' ';
            ++p;
            continue;
        }

        if (*p != '<') {
            res += *p;
            continue;
        }

        const char *next = strchr(p, '>');
        if (!next) {
            res += *p;
            continue;
        }

        bool closing = false;
        const std::string tag(p + 1, next - p - 1);
        const std::string name = html_tag_name(p + 1, next, closing);
        if (name == "br" || name == "hr") {
            append_newline(res);
        } else if (name == "p" || name == "div" || name == "tr" || name == "table" || name == "ol" || name == "ul") {
            append_newline(res);
        } else if (name == "li") {
            append_newline(res);
            if (!closing)
                res += "- ";
        } else if (name == "b" || name == "strong") {
            if (colorize_output) {
                if (closing)
                    remove_html_style(styles, HTML_STYLE_BOLD);
                else
                    styles.push_back({ HTML_STYLE_BOLD, nullptr });
                append_current_html_style(res, styles);
            }
        } else if (name == "i" || name == "em") {
            if (colorize_output) {
                if (closing)
                    remove_html_style(styles, HTML_STYLE_ITALIC);
                else
                    styles.push_back({ HTML_STYLE_ITALIC, nullptr });
                append_current_html_style(res, styles);
            }
        } else if (name == "tt" || name == "code") {
            if (colorize_output) {
                if (closing)
                    remove_html_style(styles, HTML_STYLE_BOLD);
                else
                    styles.push_back({ HTML_STYLE_BOLD, nullptr });
                append_current_html_style(res, styles);
            }
        } else if (name == "font") {
            if (colorize_output) {
                if (closing) {
                    if (remove_html_style(styles, HTML_STYLE_FONT_COLOR))
                        append_current_html_style(res, styles);
                } else {
                    const char *color_code = html_color_sgr_code(html_attribute_value(tag, "color"));
                    if (color_code) {
                        styles.push_back({ HTML_STYLE_FONT_COLOR, color_code });
                        append_current_html_style(res, styles);
                    }
                }
            }
        } else if (name == "span") {
            if (colorize_output) {
                if (closing) {
                    if (remove_html_style(styles, HTML_STYLE_SPAN_COLOR))
                        append_current_html_style(res, styles);
                } else {
                    const char *color_code = html_color_sgr_code(html_style_color(html_attribute_value(tag, "style")));
                    if (color_code) {
                        styles.push_back({ HTML_STYLE_SPAN_COLOR, color_code });
                        append_current_html_style(res, styles);
                    }
                }
            }
        }

        p = next;
    }

    if (colorize_output && !styles.empty())
        res += ESC_END;
    strip_trailing_inline_space(res);
    return res;
}

static std::string xdxf2text(const char *p, bool colorize_output)
{
    std::string res;
    for (; *p; ++p) {
        if (*p != '<') {
            if (g_str_has_prefix(p, "&gt;")) {
                res += ">";
                p += 3;
            } else if (g_str_has_prefix(p, "&lt;")) {
                res += "<";
                p += 3;
            } else if (g_str_has_prefix(p, "&amp;")) {
                res += "&";
                p += 4;
            } else if (g_str_has_prefix(p, "&quot;")) {
                res += "\"";
                p += 5;
            } else if (g_str_has_prefix(p, "&apos;")) {
                res += "\'";
                p += 5;
            } else
                res += *p;
            continue;
        }

        const char *next = strchr(p, '>');
        if (!next)
            continue;

        const std::string name(p + 1, next - p - 1);

        if (name == "abr")
            res += colorize_output ? ABR_VISFMT : "";
        else if (name == "/abr")
            res += colorize_output ? ESC_END : "";
        else if (name == "k") {
            const char *begin = next;
            if ((next = strstr(begin, "</k>")) != nullptr)
                next += sizeof("</k>") - 1 - 1;
            else
                next = begin;
        } else if (name == "kref") {
            res += colorize_output ? KREF_VISFMT : "";
        } else if (name == "/kref") {
            res += colorize_output ? ESC_END : "";
        } else if (name == "b")
            res += colorize_output ? ESC_BOLD : "";
        else if (name == "/b")
            res += colorize_output ? ESC_END : "";
        else if (name == "i")
            res += colorize_output ? ESC_ITALIC : "";
        else if (name == "/i")
            res += colorize_output ? ESC_END : "";
        else if (name == "tr") {
            if (colorize_output)
                res += TRANSCRIPTION_VISFMT;
            res += "[";
        } else if (name == "/tr") {
            res += "]";
            if (colorize_output)
                res += ESC_END;
        } else if (name == "ex")
            res += colorize_output ? EXAMPLE_VISFMT : "";
        else if (name == "/ex")
            res += colorize_output ? ESC_END : "";
        else if (!name.empty() && name[0] == 'c' && name != "co") {
            std::string::size_type pos = name.find("code");
            if (pos != std::string::npos) {
                pos += sizeof("code=\"") - 1;
                std::string::size_type end_pos = name.find("\"");
                const std::string color(name, pos, end_pos - pos);
                res += "";
            } else {
                res += "";
            }
        } else if (name == "/c")
            res += "";

        p = next;
    }
    return res;
}

static std::string parse_data(const gchar *data, bool colorize_output)
{
    if (!data)
        return "";

    std::string res;
    guint32 data_size, sec_size = 0;
    gchar *m_str;
    const gchar *p = data;
    data_size = get_uint32(p);
    p += sizeof(guint32);
    while (guint32(p - data) < data_size) {
        switch (*p++) {
        case 'w': // WikiMedia markup data
        case 'm': // plain text, utf-8
        case 'l': // not utf-8, some other locale encoding, discouraged, need more work...
            sec_size = strlen(p);
            if (sec_size) {
                res += "\n";
                m_str = g_strndup(p, sec_size);
                res += m_str;
                g_free(m_str);
            }
            sec_size++;
            break;
        case 'h': // HTML data
            sec_size = strlen(p);
            if (sec_size) {
                res += "\n";
                m_str = g_strndup(p, sec_size);
                res += html2text(m_str, colorize_output);
                g_free(m_str);
            }
            sec_size++;
            break;
        case 'g': // pango markup data
        case 'x': // xdxf
            sec_size = strlen(p);
            if (sec_size) {
                res += "\n";
                m_str = g_strndup(p, sec_size);
                res += xdxf2text(m_str, colorize_output);
                g_free(m_str);
            }
            sec_size++;
            break;
        case 't': // english phonetic string
            sec_size = strlen(p);
            if (sec_size) {
                res += "\n";
                if (colorize_output)
                    res += TRANSCRIPTION_VISFMT;
                res += "[" + std::string(p, sec_size) + "]";
                if (colorize_output)
                    res += ESC_END;
            }
            sec_size++;
            break;
        case 'k': // KingSoft PowerWord data
        case 'y': // chinese YinBiao or japanese kana, utf-8
            sec_size = strlen(p);
            if (sec_size)
                res += std::string(p, sec_size);
            sec_size++;
            break;
        case 'W': // wav file
        case 'P': // picture data
            sec_size = get_uint32(p);
            sec_size += sizeof(guint32);
            break;
        }
        p += sec_size;
    }

    return res;
}

void Library::SimpleLookup(const std::string &str, TSearchResultList &res_list)
{
    std::set<glong> wordIdxs;
    res_list.reserve(ndicts());
    for (gint idict = 0; idict < ndicts(); ++idict) {
        wordIdxs.clear();
        if (SimpleLookupWord(str.c_str(), wordIdxs, idict))
            for (auto &wordIdx : wordIdxs)
                res_list.push_back(
                    TSearchResult(dict_name(idict),
                                  poGetWord(wordIdx, idict),
                                  parse_data(poGetWordData(wordIdx, idict),
                                             colorize_output_ && !json_)));
    }
}

void Library::LookupWithFuzzy(const std::string &str, TSearchResultList &res_list)
{
    static const int MAXFUZZY = 10;

    gchar *fuzzy_res[MAXFUZZY];
    if (!Libs::LookupWithFuzzy(str.c_str(), fuzzy_res, MAXFUZZY))
        return;

    for (gchar **p = fuzzy_res, **end = (fuzzy_res + MAXFUZZY); p != end && *p; ++p) {
        SimpleLookup(*p, res_list);
        g_free(*p);
    }
}

void Library::LookupWithRule(const std::string &str, TSearchResultList &res_list)
{
    std::vector<gchar *> match_res((MAX_MATCH_ITEM_PER_LIB)*ndicts());

    const gint nfound = Libs::LookupWithRule(str.c_str(), &match_res[0]);
    if (nfound == 0)
        return;

    for (gint i = 0; i < nfound; ++i) {
        SimpleLookup(match_res[i], res_list);
        g_free(match_res[i]);
    }
}

void Library::LookupData(const std::string &str, TSearchResultList &res_list)
{
    std::vector<std::vector<gchar *>> drl(ndicts());
    if (!Libs::LookupData(str.c_str(), &drl[0]))
        return;
    for (int idict = 0; idict < ndicts(); ++idict)
        for (gchar *res : drl[idict]) {
            SimpleLookup(res, res_list);
            g_free(res);
        }
}

void Library::print_search_result(FILE *out, const TSearchResult &res, bool &first_result)
{
    std::string loc_bookname, loc_def, loc_exp;

    if (!utf8_output_) {
        loc_bookname = utf8_to_locale_ign_err(res.bookname);
        loc_def = utf8_to_locale_ign_err(res.def);
        loc_exp = utf8_to_locale_ign_err(res.exp);
    }
    if (json_) {
        if (!first_result) {
            fputs(",", out);
        } else {
            first_result = false;
        }
        fprintf(out, "{\"dict\": \"%s\",\"word\":\"%s\",\"definition\":\"%s\"}",
                json_escape_string(res.bookname).c_str(),
                json_escape_string(res.def).c_str(),
                json_escape_string(res.exp).c_str());

    } else {
        fprintf(out,
                "-->%s%s%s\n"
                "-->%s%s%s\n"
                "%s\n\n",
                colorize_output_ ? NAME_OF_DICT_VISFMT : "",
                utf8_output_ ? res.bookname.c_str() : loc_bookname.c_str(),
                colorize_output_ ? ESC_END : "",
                colorize_output_ ? SEARCH_TERM_VISFMT : "",
                utf8_output_ ? res.def.c_str() : loc_def.c_str(),
                colorize_output_ ? ESC_END : "",
                utf8_output_ ? res.exp.c_str() : loc_exp.c_str());
    }
}

namespace
{
class sdcv_pager final
{
public:
    explicit sdcv_pager(bool ignore_env = false)
    {
        output = stdout;
        if (ignore_env) {
            return;
        }
        const gchar *pager = g_getenv("SDCV_PAGER");
        if (pager && (output = popen(pager, "w")) == nullptr) {
            perror(_("popen failed"));
            output = stdout;
        }
    }
    sdcv_pager(const sdcv_pager &) = delete;
    sdcv_pager &operator=(const sdcv_pager &) = delete;
    ~sdcv_pager()
    {
        if (output != stdout) {
            pclose(output);
        }
    }
    FILE *get_stream() { return output; }

private:
    FILE *output;
};
} // namespace

search_result Library::process_phrase(const char *loc_str, IReadLine &io, bool force)
{
    if (nullptr == loc_str)
        return SEARCH_SUCCESS;

    std::string query;

    analyze_query(loc_str, query);
    if (!query.empty())
        io.add_to_history(query.c_str());

    gsize bytes_read;
    gsize bytes_written;
    glib::Error err;
    search_result rval = SEARCH_SUCCESS;
    glib::CharStr str;
    if (!utf8_input_)
        str.reset(g_locale_to_utf8(loc_str, -1, &bytes_read, &bytes_written, get_addr(err)));
    else
        str.reset(g_strdup(loc_str));

    if (nullptr == get_impl(str)) {
        fprintf(stderr, _("Can not convert %s to utf8.\n"), loc_str);
        fprintf(stderr, "%s\n", err->message);
        return SEARCH_FAILURE;
    }

    if (str[0] == '\0')
        return SEARCH_SUCCESS;

    TSearchResultList res_list;

    switch (analyze_query(get_impl(str), query)) {
    case qtFUZZY:
        LookupWithFuzzy(query, res_list);
        break;
    case qtREGEXP:
        LookupWithRule(query, res_list);
        break;
    case qtSIMPLE:
        SimpleLookup(get_impl(str), res_list);
        if (res_list.empty() && fuzzy_)
            LookupWithFuzzy(get_impl(str), res_list);
        break;
    case qtDATA:
        LookupData(query, res_list);
        break;
    default:
        /*nothing*/;
    }

    bool first_result = true;
    if (json_) {
        fputc('[', stdout);
    }
    if (!res_list.empty()) {
        /* try to be more clever, if there are
		   one or zero results per dictionary show all
		*/
        bool show_all_results = true;
        typedef std::map<std::string, int, std::less<std::string>> DictResMap;
        if (!force) {
            DictResMap res_per_dict;
            for (const TSearchResult &search_res : res_list) {
                auto r = res_per_dict.equal_range(search_res.bookname);
                DictResMap tmp(r.first, r.second);
                if (tmp.empty()) //there are no yet such bookname in map
                    res_per_dict.insert(DictResMap::value_type(search_res.bookname, 1));
                else {
                    ++((tmp.begin())->second);
                    if (tmp.begin()->second > 1) {
                        show_all_results = false;
                        break;
                    }
                }
            }
        } //if (!force)

        if (!show_all_results && !force) {
            if (!json_) {
                printf(_("Found %zu items, similar to %s.\n"), res_list.size(),
                       utf8_output_ ? get_impl(str) : utf8_to_locale_ign_err(get_impl(str)).c_str());
            }
            for (size_t i = 0; i < res_list.size(); ++i) {
                const std::string loc_bookname = utf8_to_locale_ign_err(res_list[i].bookname);
                const std::string loc_def = utf8_to_locale_ign_err(res_list[i].def);
                printf("%zu)%s%s%s-->%s%s%s\n", i,
                       colorize_output_ ? NAME_OF_DICT_VISFMT : "",
                       utf8_output_ ? res_list[i].bookname.c_str() : loc_bookname.c_str(),
                       colorize_output_ ? ESC_END : "",
                       colorize_output_ ? SEARCH_TERM_VISFMT : "",
                       utf8_output_ ? res_list[i].def.c_str() : loc_def.c_str(),
                       colorize_output_ ? ESC_END : "");
            }
            int choise;
            for (;;) {
                std::string str_choise;
                io.read(_("Your choice[-1 to abort]: "), str_choise);
                sscanf(str_choise.c_str(), "%d", &choise);
                if (choise >= 0 && choise < int(res_list.size())) {
                    sdcv_pager pager;
                    io.add_to_history(res_list[choise].def.c_str());
                    print_search_result(pager.get_stream(), res_list[choise], first_result);
                    break;
                } else if (choise == -1) {
                    break;
                } else
                    printf(_("Invalid choice.\nIt must be from 0 to %zu or -1.\n"),
                           res_list.size() - 1);
            }
        } else {
            sdcv_pager pager(force || json_);
            if (!json_) {
                fprintf(pager.get_stream(), _("Found %zu items, similar to %s.\n"),
                        res_list.size(), utf8_output_ ? get_impl(str) : utf8_to_locale_ign_err(get_impl(str)).c_str());
            }
            for (const TSearchResult &search_res : res_list) {
                print_search_result(pager.get_stream(), search_res, first_result);
            }
        }

    } else {
        std::string loc_str;
        if (!utf8_output_)
            loc_str = utf8_to_locale_ign_err(get_impl(str));
        if (!json_)
            printf(_("Nothing similar to %s, sorry :(\n"), utf8_output_ ? get_impl(str) : loc_str.c_str());
        rval = SEARCH_NO_RESULT;
    }

    if (json_) {
        fputs("]\n", stdout);
    }
    return rval;
}
