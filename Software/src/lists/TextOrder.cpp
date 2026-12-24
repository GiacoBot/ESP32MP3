#include "TextOrder.h"

#include <ctype.h>
#include <stdint.h>
#include <stdlib.h>

int compareText(const char* a, const char* b) {
    while (*a && *b) {
        if (isdigit((uint8_t)*a) && isdigit((uint8_t)*b)) {
            char *end_a, *end_b;
            const unsigned long x = strtoul(a, &end_a, 10), y = strtoul(b, &end_b, 10);
            if (x != y) return x < y ? -1 : 1;
            a = end_a;
            b = end_b;
            continue;
        }
        // A folder comes before the files that begin with the same name
        const int x = *a == '/' ? 1 : tolower((uint8_t)*a);
        const int y = *b == '/' ? 1 : tolower((uint8_t)*b);
        if (x != y) return x - y;
        a++;
        b++;
    }
    return (uint8_t)*a - (uint8_t)*b;
}
