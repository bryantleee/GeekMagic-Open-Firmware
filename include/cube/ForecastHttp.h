// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstring>
#include <strings.h>

namespace cube {
// The fixed endpoint supports HTTP/1.0 with close-delimited or fixed-length
// JSON. No redirects, content compression, or chunked transfer coding.
template<class Next>
size_t forecastBody(Next next, char *body, size_t limit) {
    char line[257];
    bool json = false, fixed = false;
    size_t length = 0, total = 0;
    for (unsigned row = 0; ; ++row) {
        size_t n=0;
        for (;;) {
            int c=next();
            if (++total > 2048 || row >= 32) return 0;
            if (c == '\r') {
                if (next() != '\n') return 0;
                ++total;
                break;
            }
            if (c < 32 || c > 126 || n == sizeof(line)-1) return 0;
            line[n++] = char(c);
        }
        line[n]=0;
        if (!row) {
            if (strncmp(line,"HTTP/1.1 200 ",13) && strncmp(line,"HTTP/1.0 200 ",13)) return 0;
            continue;
        }
        if (!n) break;
        char *v=strchr(line,':');
        if (!v) return 0;
        *v++=0;
        if (strchr(line,' ')) return 0;
        while (*v==' ') ++v;
        if (!strcasecmp(line,"Content-Type")) {
            if (json || strncasecmp(v,"application/json",16) || (v[16] && v[16]!=';')) return 0;
            json = true;
        } else if (!strcasecmp(line,"Transfer-Encoding") || !strcasecmp(line,"Content-Encoding")) {
            return 0;
        } else if (!strcasecmp(line,"Content-Length")) {
            if (fixed || !*v) return 0;
            fixed = true;
            for (; *v; ++v) {
                if (*v<'0' || *v>'9') return 0;
                length=length*10+(*v-'0');
                if (length>limit) return 0;
            }
        }
    }
    if (!json) return 0;
    size_t used=0;
    while (!fixed || used<length) {
        int c=next();
        if (c == -1 && !fixed) break;
        if (c <= 0 || used == limit) return 0;
        body[used++]=char(c);
    }
    while (used && strchr("\r\n \t",body[used-1])) --used;
    return used && body[0]=='{' && body[used-1]=='}' ? used : 0;
}
} // namespace cube
