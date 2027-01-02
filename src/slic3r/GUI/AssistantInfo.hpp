#pragma once
// The texts of the Project tab. A project keeps descriptions as HTML; the assistant only reads and writes plain text with
// a few marks: "## " for a heading, "- " for a list and ** around bold text. So a provider never writes HTML itself.
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string>
#include <vector>

namespace Slic3r { namespace GUI {

namespace AssistantInfo {

inline std::string trimmed(const std::string &text)
{
    const auto from = text.find_first_not_of(" \t\r\n"), to = text.find_last_not_of(" \t\r\n");
    return from == std::string::npos ? std::string() : text.substr(from, to - from + 1);
}

// One line, without any markup of its own except for ** around bold text.
inline std::string html_line(const std::string &line)
{
    std::string html;
    bool        bold = false;
    for (size_t i = 0; i < line.size(); ++i) {
        if (line.compare(i, 2, "**") == 0 && (bold || line.find("**", i + 2) != std::string::npos)) {
            html += bold ? "</strong>" : "<strong>";
            bold = !bold;
            ++i;
        } else if (line[i] == '&') html += "&amp;";
        else if (line[i] == '<') html += "&lt;";
        else if (line[i] == '>') html += "&gt;";
        else html += line[i];
    }
    return html;
}

inline std::string to_html(const std::string &text)
{
    std::string html, paragraph;
    bool        list  = false;
    auto        close = [&] {
        if (!paragraph.empty()) html += "<p>" + paragraph + "</p>";
        if (list) html += "</ul>";
        paragraph.clear();
        list = false;
    };
    for (size_t from = 0; from <= text.size();) {
        const auto        end  = std::min(text.find('\n', from), text.size());
        const std::string line = trimmed(text.substr(from, end - from));
        from = end + 1;
        const size_t marks = line.find_first_not_of('#');
        if (line.empty()) close();
        else if (marks != std::string::npos && marks > 0 && marks <= 6 && line[marks] == ' ') {
            close();
            html += "<h4>" + html_line(trimmed(line.substr(marks))) + "</h4>"; // the titles of the page itself are not much larger
        } else if (line.compare(0, 2, "- ") == 0 || line.compare(0, 2, "* ") == 0) {
            if (!list) {
                close();
                html += "<ul>";
                list = true;
            }
            html += "<li>" + html_line(trimmed(line.substr(2))) + "</li>";
        } else {
            if (list) close();
            paragraph += (paragraph.empty() ? "" : "<br>") + html_line(line);
        }
    }
    close();
    return html;
}

inline void append_utf8(std::string &text, unsigned long code)
{
    if (code == 0 || code > 0x10FFFF || (code >= 0xD800 && code < 0xE000)) return;
    if (code < 0x80) text += char(code);
    else if (code < 0x800) { text += char(0xC0 | code >> 6); text += char(0x80 | (code & 0x3F)); }
    else if (code < 0x10000) { text += char(0xE0 | code >> 12); text += char(0x80 | (code >> 6 & 0x3F)); text += char(0x80 | (code & 0x3F)); }
    else { text += char(0xF0 | code >> 18); text += char(0x80 | (code >> 12 & 0x3F)); text += char(0x80 | (code >> 6 & 0x3F)); text += char(0x80 | (code & 0x3F)); }
}

// Replaces &lt; and the like, once.
inline std::string unescaped(const std::string &text)
{
    static const std::vector<std::pair<std::string, std::string>> names = {{"lt", "<"}, {"gt", ">"}, {"amp", "&"}, {"quot", "\""}, {"apos", "'"}, {"nbsp", " "}};
    std::string plain;
    for (size_t i = 0; i < text.size(); ++i) {
        const auto end = text[i] == '&' ? text.find(';', i) : std::string::npos;
        if (end == std::string::npos || end - i > 10) { plain += text[i]; continue; }
        const std::string name  = text.substr(i + 1, end - i - 1);
        const auto        known = std::find_if(names.begin(), names.end(), [&name](const auto &one) { return one.first == name; });
        if (known != names.end()) plain += known->second;
        else if (name.size() > 1 && name[0] == '#') {
            const bool hex = name[1] == 'x' || name[1] == 'X';
            append_utf8(plain, std::strtoul(name.c_str() + (hex ? 2 : 1), nullptr, hex ? 16 : 10));
        } else { plain += text[i]; continue; }
        i = end;
    }
    return plain;
}

inline bool has_tag(const std::string &html, const std::string &name)
{
    std::string lower = html;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    for (size_t at = lower.find("<" + name); at != std::string::npos; at = lower.find("<" + name, at + 1))
        if (at + name.size() + 1 >= lower.size() || !std::isalnum((unsigned char) lower[at + name.size() + 1])) return true;
    return false;
}
inline bool has_picture(const std::string &html) { return has_tag(html, "img") || has_tag(html, "video"); }
inline bool has_link(const std::string &html) { return has_tag(html, "a") || has_tag(html, "iframe"); }

inline std::string to_text(const std::string &html)
{
    std::string text;
    int         items = 0; // of lists, that are open
    auto new_line = [&text](size_t count) { // never more than one empty line, and none at the start
        while (!text.empty() && text.back() == ' ') text.pop_back();
        size_t have = 0;
        while (have < text.size() && text[text.size() - 1 - have] == '\n') ++have;
        if (!text.empty() && have < count) text.append(count - have, '\n');
    };
    for (size_t i = 0; i < html.size();) {
        if (html[i] != '<') {
            const auto  end  = std::min(html.find('<', i), html.size());
            std::string some = html.substr(i, end - i);
            for (char &c : some) // as a browser does
                if (c == '\n' || c == '\r' || c == '\t') c = ' ';
            if (some.find_first_not_of(' ') != std::string::npos || (!text.empty() && text.back() != '\n')) text += unescaped(some);
            i = end;
            continue;
        }
        const auto end = html.find('>', i);
        if (end == std::string::npos) break;
        size_t at = i + 1;
        const bool closes = at < end && html[at] == '/';
        if (closes) ++at;
        std::string tag;
        for (; at < end && std::isalnum((unsigned char) html[at]); ++at) tag += char(std::tolower((unsigned char) html[at]));
        i = end + 1;
        if (!closes && (tag == "script" || tag == "style")) { // what is in there is no text
            const auto stop = html.find("</", i);
            i = stop == std::string::npos ? html.size() : stop;
        } else if (tag == "br") new_line(1);
        else if (tag == "li") {
            new_line(1);
            items = std::max(0, items + (closes ? -1 : 1));
            if (!closes) text += "- ";
        }
        else if (tag.size() == 2 && tag[0] == 'h' && tag[1] >= '1' && tag[1] <= '6') { new_line(closes ? 1 : 2); if (!closes) text += "## "; }
        else if (tag == "p" || tag == "ul" || tag == "ol" || tag == "div" || tag == "table") {
            // Inside an item of a list a paragraph is not a new one, and a heading stays with what follows.
            const auto line    = text.find_last_not_of('\n') == std::string::npos ? std::string::npos : text.rfind('\n', text.find_last_not_of('\n'));
            const bool heading = text.compare(line == std::string::npos ? 0 : line + 1, 3, "## ") == 0;
            const bool started = text.size() >= 2 && text.compare(text.size() - 2, 2, "- ") == 0;
            if (!started) new_line(tag == "div" || items > 0 || heading ? 1 : 2);
        } else if (tag == "tr") new_line(1);
        else if (tag == "strong" || tag == "b") text += "**";
        else if (tag == "img") text += "[picture]";
    }
    return trimmed(text);
}

} // namespace AssistantInfo

}} // namespace Slic3r::GUI
