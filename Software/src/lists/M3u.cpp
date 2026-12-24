#include "M3u.h"

#include <stdint.h>
#include <string.h>

static bool isUtf8(const std::string& s) {
    int more = 0;
    for (const char ch : s) {
        const uint8_t c = ch;
        if (more) {
            if ((c & 0xC0) != 0x80) return false;
            more--;
        } else if (c >= 0x80) {
            if (c < 0xC2 || c > 0xF4) return false;
            more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
        }
    }
    return more == 0;
}

static std::string fromLatin1(const std::string& s) {
    std::string out;
    for (const char ch : s) {
        const uint8_t c = ch;
        if (c < 0x80) {
            out += ch;
        } else {
            out += (char)(0xC0 | c >> 6);
            out += (char)(0x80 | (c & 0x3F));
        }
    }
    return out;
}

// Removes the "." and ".." folders
static std::string simplify(const std::string& path) {
    std::string out;
    size_t pos = 0;
    while (pos < path.size()) {
        size_t end = path.find('/', pos);
        if (end == std::string::npos) end = path.size();
        const std::string name = path.substr(pos, end - pos);
        if (name == "..") {
            const size_t parent = out.rfind('/');
            out.erase(parent == std::string::npos ? 0 : parent);
        } else if (!name.empty() && name != ".") {
            out += "/" + name;
        }
        pos = end + 1;
    }
    return out;
}

bool M3u::next(const char*& pos, const char* end, std::string& path) {
    while (pos < end) {
        const char* start = pos;
        while (pos < end && *pos != '\n' && *pos != '\r') pos++;
        const char* stop = pos;
        while (pos < end && (*pos == '\n' || *pos == '\r')) pos++;

        if (stop - start >= 3 && !memcmp(start, "\xEF\xBB\xBF", 3)) start += 3;  // UTF-8 mark
        while (start < stop && (*start == ' ' || *start == '\t')) start++;
        while (stop > start && (stop[-1] == ' ' || stop[-1] == '\t')) stop--;
        if (start == stop || *start == '#') continue;

        path.assign(start, stop);
        for (char& c : path) {
            if (c == '\\') c = '/';
        }
        if (!isUtf8(path)) path = fromLatin1(path);
        return true;
    }
    return false;
}

std::vector<std::string> M3u::places(const std::string& path, const std::string& folder) {
    std::vector<std::string> out;
    const bool drive = path.size() > 2 && path[1] == ':' && path[2] == '/';
    if (path[0] != '/' && !drive) out.push_back(simplify(folder + "/" + path));
    // On the card the first folders of the computer may be missing
    std::string rest = simplify(drive ? path.substr(2) : path);
    while (!rest.empty()) {
        out.push_back(rest);
        const size_t slash = rest.find('/', 1);
        if (slash == std::string::npos) break;
        rest.erase(0, slash);
    }
    if (!folder.empty() && !rest.empty()) out.push_back(folder + rest);
    return out;
}
