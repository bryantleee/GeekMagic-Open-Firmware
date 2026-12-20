// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "cube/Policy.h"
#include <strings.h>

namespace cube {
// Single request per connection. Accept fixed lengths only, no pipelining.
struct Request {
    char method[8]{};
    char path[56]{};
    char bearer[65]{};
    char file[29]{};
    size_t length = 0;
    bool hasLength = false;
    bool json = false;
    bool binary = false;

    bool firstLine(char *line) {
        char *target = strchr(line, ' ');
        if (!target || target == line || size_t(target-line) >= sizeof(method)) return false;
        *target++ = 0;
        char *version = strchr(target, ' ');
        if (!version || size_t(version-target) >= sizeof(path)) return false;
        *version++ = 0;
        if (strcmp(version, "HTTP/1.1") && strcmp(version, "HTTP/1.0")) return false;
        strcpy(method, line);
        strcpy(path, target);
        return true;
    }

    bool header(char *line) {
        char *value = strchr(line, ':');
        if (!value || value == line) return false;
        *value++ = 0;
        if (strpbrk(line, " \t")) return false;
        while (*value == ' ' || *value == '\t') ++value;
        if (!strcasecmp(line, "Authorization")) {
            if (*bearer || strncasecmp(value, "Bearer ", 7) || strlen(value+7) != 64) return false;
            strcpy(bearer, value+7);
        } else if (!strcasecmp(line, "Content-Length")) {
            if (hasLength || !*value) return false;
            hasLength = true;
            while (*value) {
                if (*value < '0' || *value > '9') return false;
                length = length*10 + (*value++ - '0');
                if (length > 1048576) return false;
            }
        } else if (!strcasecmp(line, "Content-Type")) {
            if (json || binary) return false;
            json = !strcasecmp(value, "application/json");
            binary = !strcasecmp(value, "application/octet-stream") || !strcasecmp(value, "image/gif");
            if (!json && !binary) return false;
        } else if (!strcasecmp(line, "X-Filename")) {
            if (*file || !validGifName(value)) return false;
            strcpy(file, value);
        } else if (!strcasecmp(line, "Transfer-Encoding") || !strcasecmp(line, "Expect")) {
            return false;
        }
        return true;
    }
};
} // namespace cube
